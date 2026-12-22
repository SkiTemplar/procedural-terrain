"""Verificación del LOD2 del kit leyendo los .glb exportados (sin Blender).

Uso desde la raíz del repo:
  uv run python tools/blender/verify_lods.py [carpeta_modelos] [--antes <carpeta_previa>]

Una línea por malla y código de salida 1 si algo falla. Comprueba:
- Nombres: <especie>_v<k>_lod<j> con k = 0..2 y j = 0..2 en cada fichero.
- LOD2: triángulos dentro del presupuesto de lod2_spec; altura y radio en XZ
  dentro del ±5 % del LOD0 de la misma variante; base en y = 0; color medio
  de copa (y de corteza) ponderado por área dentro del ±5 % por canal;
  corteza visible bajo la copa si el LOD0 la tiene; cada pieza cerrada
  (cada arista compartida por dos triángulos en sentidos opuestos) y con
  volumen positivo (caras hacia fuera); normales unitarias y coherentes con
  el sentido de giro; mismos atributos de vértice que el LOD0.
- Con --antes: los LOD0 y LOD1 tienen los mismos triángulos y la misma caja
  que en la carpeta previa.
"""

import json
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import lod2_spec as spec  # noqa: E402

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
VARIANTS = 3
LODS = 3
UP = 1  # glTF: +Y arriba

_COMP = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4),
         5126: ("f", 4)}
_NORM = {5121: 255.0, 5123: 65535.0}
_NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


# --------------------------------------------------------------------------
# Lectura de GLB
# --------------------------------------------------------------------------

def _chunks(data):
    if len(data) < 20 or data[:4] != b"glTF":
        raise ValueError("no es un GLB")
    pos, doc, binary = 12, None, b""
    while pos + 8 <= len(data):
        length, kind = struct.unpack_from("<II", data, pos)
        body = data[pos + 8:pos + 8 + length]
        if kind == 0x4E4F534A:
            doc = json.loads(body.decode("utf-8"))
        elif kind == 0x004E4942:
            binary = body
        pos += 8 + length
    if doc is None:
        raise ValueError("GLB sin trozo JSON")
    return doc, binary


def _accessor(doc, binary, index):
    acc = doc["accessors"][index]
    view = doc["bufferViews"][acc["bufferView"]]
    fmt, size = _COMP[acc["componentType"]]
    n = _NCOMP[acc["type"]]
    stride = view.get("byteStride", size * n)
    base = view.get("byteOffset", 0) + acc.get("byteOffset", 0)
    scale = _NORM.get(acc["componentType"]) if acc.get("normalized") else None
    out = []
    for i in range(acc["count"]):
        vals = struct.unpack_from("<" + fmt * n, binary, base + i * stride)
        out.append(tuple(v / scale for v in vals) if scale else vals)
    return out, (acc["componentType"], acc["type"], bool(acc.get("normalized")))


def read_glb(path):
    """{nombre: malla} con posiciones, normales, colores, índices y la firma
    de atributos (tipo de componente y forma de cada uno)."""
    with open(path, "rb") as f:
        doc, binary = _chunks(f.read())
    meshes = {}
    for node in doc.get("nodes", []):
        if "mesh" not in node:
            continue
        prims = doc["meshes"][node["mesh"]]["primitives"]
        if len(prims) != 1:
            raise ValueError(f"{node.get('name')}: se espera una primitiva")
        attrs = prims[0]["attributes"]
        data, signature = {}, {}
        for key in sorted(attrs):
            data[key], signature[key] = _accessor(doc, binary, attrs[key])
        idx, _ = _accessor(doc, binary, prims[0]["indices"])
        meshes[node.get("name", "")] = {
            "pos": data["POSITION"], "nor": data.get("NORMAL", []),
            "col": data.get("COLOR_0", []), "idx": [i[0] for i in idx],
            "signature": signature, "mode": prims[0].get("mode", 4),
            "transform": any(k in node for k in ("matrix", "translation", "rotation", "scale")),
        }
    return meshes


# --------------------------------------------------------------------------
# Medidas
# --------------------------------------------------------------------------

def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def measure(m, species):
    pos, idx = m["pos"], m["idx"]
    tris = [(idx[i], idx[i + 1], idx[i + 2]) for i in range(0, len(idx) - 2, 3)]
    pts = [tuple(pos[i] for i in t) for t in tris]
    colors = [m["col"][t[0]][:3] for t in tris]
    lo = [min(p[k] for p in pos) for k in range(3)]
    hi = [max(p[k] for p in pos) for k in range(3)]
    out = {"tris": len(tris), "lo": lo, "hi": hi, "height": hi[UP] - lo[UP],
           "radius": max(math.hypot(p[0], p[2]) for p in pos)}
    for name, test in (("crown", lambda c: spec.is_crown(species, c)),
                       ("wood", lambda c: not spec.is_crown(species, c))):
        area, acc = 0.0, [0.0, 0.0, 0.0]
        for t, c in zip(pts, colors):
            if test(c):
                a = spec.tri_area(*t)
                area += a
                for k in range(3):
                    acc[k] += a * c[k]
        out[name] = tuple(x / area for x in acc) if area > 0.0 else None
    out["visible_wood"] = spec.visible_wood_area(pts, colors, species, UP)
    out["pts"], out["tri_idx"], out["colors"] = pts, tris, colors
    return out


def closed_and_outward(m):
    """Suelda por posición exacta; cada pieza conexa debe ser cerrada y
    orientada (cada arista dirigida aparece una vez y su inversa otra) y
    tener volumen con signo positivo. Devuelve los fallos encontrados."""
    weld = {}
    ids = [weld.setdefault(tuple(p), len(weld)) for p in m["pos"]]
    idx = m["idx"]
    tris = [(ids[idx[i]], ids[idx[i + 1]], ids[idx[i + 2]]) for i in range(0, len(idx) - 2, 3)]
    coords = {v: k for k, v in weld.items()}
    errors = []
    edges = {}
    for t in tris:
        if len(set(t)) < 3 or spec.tri_area(*(coords[v] for v in t)) < 1e-8:
            errors.append("triángulo degenerado")
            continue
        for a, b in ((t[0], t[1]), (t[1], t[2]), (t[2], t[0])):
            edges[(a, b)] = edges.get((a, b), 0) + 1
    open_edges = sum(1 for (a, b), n in edges.items() if n != 1 or edges.get((b, a), 0) != 1)
    if open_edges:
        errors.append(f"{open_edges} aristas abiertas o mal orientadas")
    parent = list(range(len(weld)))

    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    for t in tris:
        for v in t[1:]:
            parent[find(v)] = find(t[0])
    volume = {}
    for t in tris:
        a, b, c = (coords[v] for v in t)
        root = find(t[0])
        volume[root] = volume.get(root, 0.0) + _dot(a, _cross(b, c)) / 6.0
    bad = [v for v in volume.values() if v <= 0.0]
    if bad:
        errors.append(f"{len(bad)} piezas con volumen no positivo (caras hacia dentro)")
    return errors, len(volume)


def normals_ok(m, meas):
    errors = []
    if any(abs(math.sqrt(_dot(n, n)) - 1.0) > 1e-3 for n in m["nor"]):
        errors.append("normales no unitarias")
    inverted = 0
    for (ia, _, _), (a, b, c) in zip(meas["tri_idx"], meas["pts"]):
        if _dot(_cross(_sub(b, a), _sub(c, a)), m["nor"][ia]) < 0.0:
            inverted += 1
    if inverted:
        errors.append(f"{inverted} triángulos con la normal invertida")
    cols = [c[:3] for c in m["col"]]
    if any(not 0.0 <= x <= 1.0 for c in cols for x in c):
        errors.append("color fuera de [0, 1]")
    if all(max(abs(c[k] - cols[0][k]) for k in range(3)) <= 1e-3 for c in cols):
        errors.append("color uniforme")
    return errors


def _rel(a, b):
    return abs(a / b - 1.0) if b else (0.0 if a == 0 else math.inf)


# --------------------------------------------------------------------------
# Comprobaciones
# --------------------------------------------------------------------------

def check_lod2(species, name, m, meas, ref, ref_mesh):
    budget = spec.LOD2_BUDGET[species]
    tol = spec.BOUNDS_TOLERANCE
    errors = []
    if m["mode"] != 4 or m["transform"]:
        errors.append("primitiva no triangular o nodo con transformación")
    if meas["tris"] > budget:
        errors.append(f"{meas['tris']} tri > {budget}")
    if _rel(meas["height"], ref["height"]) > tol:
        errors.append(f"altura {meas['height']:.3f} vs {ref['height']:.3f}")
    if _rel(meas["radius"], ref["radius"]) > tol:
        errors.append(f"radio XZ {meas['radius']:.3f} vs {ref['radius']:.3f}")
    if abs(meas["lo"][UP]) > 1e-3 or abs(ref["lo"][UP]) > 1e-3:
        errors.append(f"base en y = {meas['lo'][UP]:.4f}")
    for cls in ("crown", "wood"):
        a, b = meas[cls], ref[cls]
        if b is not None and a is not None:
            worst = max(_rel(a[k], b[k]) for k in range(3))
            if worst > spec.COLOR_TOLERANCE:
                errors.append(f"color medio de {cls} desviado {100 * worst:.1f} %")
        elif cls == "crown" and (a is None) != (b is None):
            errors.append("la copa aparece o desaparece respecto al LOD0")
    if ref["visible_wood"] > spec.MIN_VISIBLE_WOOD_AREA:
        if meas["visible_wood"] < spec.MIN_VISIBLE_WOOD_RATIO * ref["visible_wood"]:
            errors.append(f"tronco visible {meas['visible_wood']:.3f} m² vs "
                          f"{ref['visible_wood']:.3f} m² del LOD0")
    closed, pieces = closed_and_outward(m)
    errors += closed + normals_ok(m, meas)
    if m["signature"] != ref_mesh["signature"]:
        errors.append(f"atributos distintos del LOD0: {sorted(m['signature'])}")
    color_note = ""
    if meas["crown"] and ref["crown"]:
        color_note = f" dcopa={100 * max(_rel(meas['crown'][k], ref['crown'][k]) for k in range(3)):.1f}%"
    detail = (f"tris={meas['tris']:>3}/{budget:<3} h={100 * _rel(meas['height'], ref['height']):.1f}% "
              f"r={100 * _rel(meas['radius'], ref['radius']):.1f}%{color_note} "
              f"tronco={meas['visible_wood']:.2f}/{ref['visible_wood']:.2f}m² piezas={pieces}")
    return errors, detail


def check_unchanged(name, meas, before):
    if before is None:
        return ["no existe en la carpeta previa"]
    errors = []
    if meas["tris"] != before["tris"]:
        errors.append(f"triángulos {before['tris']} -> {meas['tris']}")
    worst = max(abs(a - b) for a, b in zip(meas["lo"] + meas["hi"], before["lo"] + before["hi"]))
    if worst > 1e-6:
        errors.append(f"caja cambiada ({worst:.2e} m)")
    return errors


def main(argv):
    args = list(argv)
    before_dir = None
    if "--antes" in args:
        i = args.index("--antes")
        before_dir = os.path.abspath(args[i + 1])
        del args[i:i + 2]
    models = os.path.abspath(args[0]) if args else os.path.join(REPO, "assets", "models")
    with open(os.path.join(models, "manifest.json"), encoding="utf-8") as f:
        manifest = json.load(f)
    failures = 0
    lines = 0
    only = os.environ.get("KIT_ESPECIES")
    for species in only.split(",") if only else sorted(spec.LOD2_BUDGET):
        entry = manifest["species"].get(species)
        if entry is None or entry.get("lod2_budget") != spec.LOD2_BUDGET[species]:
            print(f"FALLO {species}: falta en el manifiesto o sin lod2_budget correcto")
            failures += 1
            continue
        meshes = read_glb(os.path.join(models, entry["file"]))
        old = read_glb(os.path.join(before_dir, entry["file"])) if before_dir else {}
        expected = {f"{species}_v{v}_lod{lo}" for v in range(VARIANTS) for lo in range(LODS)}
        if set(meshes) != expected:
            print(f"FALLO {species}: mallas {sorted(set(meshes) ^ expected)} sobran o faltan")
            failures += 1
        for v in range(VARIANTS):
            ref_name = f"{species}_v{v}_lod0"
            if ref_name not in meshes:
                continue
            ref = measure(meshes[ref_name], species)
            for lod in range(LODS):
                name = f"{species}_v{v}_lod{lod}"
                if name not in meshes:
                    continue
                meas = ref if lod == 0 else measure(meshes[name], species)
                if lod < 2:
                    if before_dir is None:
                        continue
                    b = measure(old[name], species) if name in old else None
                    errors = check_unchanged(name, meas, b)
                    detail = f"tris={meas['tris']:>3} sin cambios respecto a la carpeta previa"
                else:
                    errors, detail = check_lod2(species, name, meshes[name], meas, ref,
                                                meshes[ref_name])
                lines += 1
                failures += bool(errors)
                status = "FALLO" if errors else "OK   "
                print(f"{status} {name:<30} {detail}" + (f"  <- {'; '.join(errors)}" if errors else ""))
    print(f"mallas comprobadas: {lines}; con fallos: {failures}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
