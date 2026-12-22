"""LOD2 de larga distancia del kit (Blender, bpy).

Se deriva del LOD0 ya terminado (asentado en z = 0 y con su altura final),
no del constructor de la especie, para heredar su caja y su color:
- "crown" (árboles, arbustos, helecho): envolvente convexa reducida de los
  vértices de copa más, si el LOD0 enseña tronco bajo la copa, una pirámide
  triangular de corteza desde la base hasta el centro de la copa.
- "hull" (rocas): envolvente convexa reducida de toda la roca.
- "palm" (palmera): pirámide de tronco y una cuña cerrada por hoja.
- "snag" (tronco muerto): tronco en prisma truncado y las dos ramas que
  más se alejan del eje, cada una como un tetraedro.
- "cactus" (saguaro): columna en prisma truncado y cada brazo como un
  tetraedro horizontal más un prisma vertical.
Todas las piezas son sólidos convexos cerrados con las caras hacia fuera
(el motor proyecta sombras con ellas). Los puntos de la envolvente se eligen
fijando los extremos del LOD0 (alto, bajo, ±X, ±Y y el más alejado del eje),
así que la caja se conserva. El color de cada clase (copa o corteza) se
reescala para que su media ponderada por área sea la del LOD0.
"""

import math

from mathutils import Vector

import kit_lib as kl
import lod2_spec as spec

STRATEGY = {"dead_snag": "snag", "cactus_saguaro": "cactus",
            "boulder": "hull", "rock_slab": "hull", "palm": "palm"}
TRUNK_SCALE = 1.15  # la pirámide de 3 caras se ve más fina que un tubo
TRUNK_TRIS = 4


# --------------------------------------------------------------------------
# Medidas del LOD0
# --------------------------------------------------------------------------

def _face_tris(mb, fi):
    f = mb.faces[fi]
    return [(mb.verts[f[0]], mb.verts[f[i]], mb.verts[f[i + 1]]) for i in range(1, len(f) - 1)]


def _face_area(mb, fi):
    return sum(spec.tri_area(*t) for t in _face_tris(mb, fi))


def _mean_color(mb, faces):
    total = 0.0
    acc = [0.0, 0.0, 0.0]
    for fi in faces:
        a = _face_area(mb, fi)
        total += a
        for k in range(3):
            acc[k] += a * mb.colors[fi][k]
    if total <= 0.0:
        raise RuntimeError("clase de color sin área")
    return tuple(c / total for c in acc)


def _classes(species, mb):
    crown = [fi for fi in range(len(mb.faces)) if spec.is_crown(species, mb.colors[fi])]
    crown_set = set(crown)
    wood = [fi for fi in range(len(mb.faces)) if fi not in crown_set]
    return crown, wood


def _visible_wood(species, mb):
    tris, colors = [], []
    for fi in range(len(mb.faces)):
        for t in _face_tris(mb, fi):
            tris.append(tuple(tuple(p) for p in t))
            colors.append(mb.colors[fi])
    return spec.visible_wood_area(tris, colors, species, up=2)


# --------------------------------------------------------------------------
# Sólidos convexos cerrados
# --------------------------------------------------------------------------

def _newell(points):
    n = Vector((0.0, 0.0, 0.0))
    for i, p in enumerate(points):
        q = points[(i + 1) % len(points)]
        n.x += (p.y - q.y) * (p.z + q.z)
        n.y += (p.z - q.z) * (p.x + q.x)
        n.z += (p.x - q.x) * (p.y + q.y)
    return n


def _add_solid(mb, verts, faces, color):
    """Añade un sólido convexo con cada cara orientada hacia fuera respecto
    a la media de sus vértices. Devuelve el rango de caras añadido."""
    center = sum(verts, Vector((0.0, 0.0, 0.0))) / len(verts)
    base = len(mb.verts)
    for v in verts:
        mb.vert(v)
    start = len(mb.faces)
    for f in faces:
        pts = [verts[i] for i in f]
        c = sum(pts, Vector((0.0, 0.0, 0.0))) / len(pts)
        idx = tuple(base + i for i in f)
        if _newell(pts).dot(c - center) < 0.0:
            idx = tuple(reversed(idx))
        mb.face(idx, color)
    return start, len(mb.faces)


def _ring(center, axis, radius, sides, phase):
    u = kl._any_perpendicular(axis)
    w = axis.cross(u).normalized()
    return [center + (u * math.cos(phase + math.tau * k / sides)
                      + w * math.sin(phase + math.tau * k / sides)) * radius
            for k in range(sides)]


def _frustum(mb, p0, p1, r0, r1, sides, color, phase=0.0, horizontal_rings=True):
    """Prisma truncado cerrado de `sides` caras: 2·sides + 2·(sides − 2)
    triángulos. Con anillos horizontales las caras laterales son planas
    aunque el eje se incline."""
    axis = Vector((0, 0, 1)) if horizontal_rings else (p1 - p0).normalized()
    if horizontal_rings:
        bottom = [p0 + Vector((math.cos(phase + math.tau * k / sides),
                               math.sin(phase + math.tau * k / sides), 0.0)) * r0
                  for k in range(sides)]
        top = [p1 + Vector((math.cos(phase + math.tau * k / sides),
                            math.sin(phase + math.tau * k / sides), 0.0)) * r1
               for k in range(sides)]
    else:
        bottom = _ring(p0, axis, r0, sides, phase)
        top = _ring(p1, axis, r1, sides, phase)
    faces = [tuple(range(sides)), tuple(range(sides, 2 * sides))]
    for k in range(sides):
        k1 = (k + 1) % sides
        faces.append((k, k1, sides + k1, sides + k))
    return _add_solid(mb, bottom + top, faces, color)


def _pyramid(mb, base_center, apex, radius, color, phase=0.0):
    """Pirámide triangular cerrada (4 triángulos) con la base perpendicular
    al eje base → vértice."""
    axis = (apex - base_center).normalized()
    if abs(axis.z) > 0.7:
        base = [base_center + Vector((math.cos(phase + math.tau * k / 3),
                                      math.sin(phase + math.tau * k / 3), 0.0)) * radius
                for k in range(3)]
    else:
        base = _ring(base_center, axis, radius, 3, phase)
    return _add_solid(mb, base + [apex], [(0, 1, 2), (0, 1, 3), (1, 2, 3), (2, 0, 3)], color)


def _farthest_order(points, count):
    """Muestreo por punto más lejano, determinista, sembrado con los extremos
    (alto, bajo, ±X, ±Y y el más alejado del eje vertical) para conservar la
    caja envolvente. Cada prefijo del resultado es el muestreo de ese tamaño."""
    unique = {}
    for p in points:
        unique.setdefault((p.x, p.y, p.z), p)
    points = list(unique.values())
    seeds = [max(range(len(points)), key=lambda i: points[i].z),
             min(range(len(points)), key=lambda i: points[i].z),
             max(range(len(points)), key=lambda i: points[i].x),
             min(range(len(points)), key=lambda i: points[i].x),
             max(range(len(points)), key=lambda i: points[i].y),
             min(range(len(points)), key=lambda i: points[i].y),
             max(range(len(points)), key=lambda i: points[i].x ** 2 + points[i].y ** 2)]
    chosen = []
    for s in seeds:
        if s not in chosen:
            chosen.append(s)
    dist = [min((p - points[c]).length for c in chosen) for p in points]
    while len(chosen) < min(count, len(points)):
        i = max(range(len(points)), key=lambda j: dist[j])
        if dist[i] <= 1e-9:
            break
        chosen.append(i)
        dist = [min(dist[j], (points[j] - points[i]).length) for j in range(len(points))]
    return [points[i].copy() for i in chosen]


def _reduced_hull(points, budget):
    """Envolvente convexa del mayor subconjunto muestreado que cabe en el
    presupuesto (una envolvente de V vértices tiene 2V − 4 triángulos)."""
    # Muchos puntos muestreados caen dentro de la envolvente: se parte de
    # más de los necesarios y se baja hasta caber en el presupuesto.
    order = _farthest_order(points, budget + 8)
    for count in range(len(order), 3, -1):
        verts, faces = kl.convex_hull(order[:count], dissolve=False)
        if sum(len(f) - 2 for f in faces) <= budget:
            return verts, faces
    raise RuntimeError("no cabe ninguna envolvente en el presupuesto")


def _add_hull(mb, points, budget, color):
    verts, faces = _reduced_hull(points, budget)
    return _add_solid(mb, verts, faces, color)


# --------------------------------------------------------------------------
# Color
# --------------------------------------------------------------------------

def _shade_to_mean(mb, faces, target, z_lo, z_hi, dark=0.8, light=1.1, under=0.8):
    """Gradiente vertical de oclusión (como en el LOD0) y reescalado para
    que la media ponderada por área sea exactamente `target`. El factor es
    escalar, así que no cambia la clase de color (copa o corteza)."""
    span = max(z_hi - z_lo, 1e-6)
    for fi in faces:
        t = kl.clamp01((mb.face_center(fi).z - z_lo) / span)
        f = kl.lerp(dark, light, t)
        if _newell([mb.verts[i] for i in mb.faces[fi]]).normalized().z < -0.35:
            f *= under
        mb.colors[fi] = kl.scale_color(target, f)
    mean = _mean_color(mb, faces)
    scale = [target[k] / mean[k] if mean[k] > 0.0 else 1.0 for k in range(3)]
    for fi in faces:
        c = mb.colors[fi]
        mb.colors[fi] = (c[0] * scale[0], c[1] * scale[1], c[2] * scale[2])


# --------------------------------------------------------------------------
# Estrategias
# --------------------------------------------------------------------------

def _crown(species, mb0, budget):
    crown, wood = _classes(species, mb0)
    if not crown:
        raise RuntimeError(f"{species}: LOD0 sin copa")
    crown_pts = [mb0.verts[i] for fi in crown for i in mb0.faces[fi]]
    has_trunk = bool(wood) and _visible_wood(species, mb0) > spec.MIN_VISIBLE_WOOD_AREA
    mb = kl.MeshBuilder()
    c0, c1 = _add_hull(mb, crown_pts, budget - (TRUNK_TRIS if has_trunk else 0), (0.5, 0.5, 0.5))
    hull_verts = {i for fi in range(c0, c1) for i in mb.faces[fi]}
    crown_center = sum((mb.verts[i] for i in hull_verts), Vector((0, 0, 0))) / len(hull_verts)
    z_lo = min(mb.verts[i].z for i in hull_verts)
    z_hi = max(mb.verts[i].z for i in hull_verts)
    _shade_to_mean(mb, range(c0, c1), _mean_color(mb0, crown), z_lo, z_hi)
    if has_trunk:
        trunk = _tubes(mb0)[0]
        base = Vector((trunk["path"][0].x, trunk["path"][0].y, 0.0))
        w0, w1 = _pyramid(mb, base, crown_center, trunk["radii"][0] * TRUNK_SCALE, (0.5, 0.5, 0.5))
        _shade_to_mean(mb, range(w0, w1), _mean_color(mb0, wood), 0.0, crown_center.z,
                       dark=0.85, light=1.05)
    return mb


def _rock_hull(species, mb0, budget):
    mb = kl.MeshBuilder()
    f0, f1 = _add_hull(mb, list(mb0.verts), budget, (0.5, 0.5, 0.5))
    lo, hi = mb.bounds()
    _shade_to_mean(mb, range(f0, f1), _mean_color(mb0, range(len(mb0.faces))), lo.z, hi.z,
                   dark=0.8, light=1.08, under=0.85)
    return mb


def _radial(p):
    return math.hypot(p.x, p.y)


def _snag(species, mb0, budget):
    """Tronco (8 triángulos) y dos ramas (4 cada una)."""
    trunk, *rest = _tubes(mb0)
    r_base = trunk["radii"][0]
    # Ramas: salen del tronco con radio de rama; las ramitas (radio < 15 %
    # del de la base del tronco) se cuelgan de la rama anterior.
    branches = []
    for part in rest:
        if part["radii"][0] >= 0.15 * r_base or not branches:
            branches.append({"start": part["path"][0], "radius": part["radii"][0],
                             "tips": [part["path"][-1]]})
        else:
            branches[-1]["tips"].append(part["path"][-1])
    for b in branches:
        b["tip"] = max(b["tips"], key=_radial)
    branches.sort(key=lambda b: -_radial(b["tip"]))
    mb = kl.MeshBuilder()
    z_top = max(v.z for v in mb0.verts)
    top = Vector((trunk["path"][-1].x, trunk["path"][-1].y, z_top))
    w0, _ = _frustum(mb, Vector((0, 0, 0)), top, r_base, trunk["radii"][-1], 3, (0.5, 0.5, 0.5))
    for b in branches[:2]:
        _pyramid(mb, b["start"], b["tip"], b["radius"], (0.5, 0.5, 0.5))
    all_faces = range(w0, len(mb.faces))
    _shade_to_mean(mb, all_faces, _mean_color(mb0, range(len(mb0.faces))), 0.0, z_top,
                   dark=0.82, light=1.05, under=0.9)
    return mb


def _cactus(species, mb0, budget):
    """Columna en prisma truncado de 4 caras (12 triángulos) y, por brazo,
    tetraedro horizontal hasta el codo y prisma vertical de 3 caras con el
    canto hacia fuera (4 + 8 triángulos)."""
    column, *arms = _tubes(mb0)
    z_top = max(v.z for v in mb0.verts)
    mb = kl.MeshBuilder()
    color = (0.5, 0.5, 0.5)
    _frustum(mb, Vector((0, 0, 0)), Vector((0, 0, z_top)), column["radii"][0],
             column["radii"][-1], 4, color, phase=math.pi / 4)
    for arm in arms:
        start, tip = arm["path"][0], arm["path"][-1]
        r = arm["radii"][0]
        elbow = Vector((tip.x, tip.y, start.z))
        az = math.atan2(tip.y, tip.x)
        _pyramid(mb, start, elbow, r, color)
        _frustum(mb, elbow - Vector((0, 0, r)), tip + Vector((0, 0, 0.8 * r)), r, r, 3, color,
                 phase=az)
    _shade_to_mean(mb, range(len(mb.faces)), _mean_color(mb0, range(len(mb0.faces))),
                   0.0, z_top, dark=0.85, light=1.08, under=0.85)
    return mb


def _palm(species, mb0, budget):
    """Tronco en pirámide (4 triángulos) y cada hoja como una cuña cerrada
    de 4: inserción, bordes plegados a media hoja y punta. Conserva la
    estrella de hojas en vez de rellenar la copa como una cúpula maciza."""
    crown, wood = _classes(species, mb0)
    trunk = _tubes(mb0)[0]
    fronds = [p["path"] for p in mb0.parts if p["kind"] == "frond"]
    mb = kl.MeshBuilder()
    for base, left, right, tip in fronds:
        _add_solid(mb, [base, left, right, tip], [(0, 1, 2), (0, 1, 3), (1, 2, 3), (2, 0, 3)],
                   (0.5, 0.5, 0.5))
    leaf_faces = range(0, len(mb.faces))
    lo, hi = mb.bounds()
    _shade_to_mean(mb, leaf_faces, _mean_color(mb0, crown), lo.z, hi.z)
    top = trunk["path"][-1]
    w0, w1 = _pyramid(mb, Vector((trunk["path"][0].x, trunk["path"][0].y, 0.0)), top,
                      trunk["radii"][0] * TRUNK_SCALE, (0.5, 0.5, 0.5))
    _shade_to_mean(mb, range(w0, w1), _mean_color(mb0, wood), 0.0, top.z, dark=0.85, light=1.05)
    return mb


def _tubes(mb):
    return [p for p in mb.parts if p["kind"] == "tube"]


BUILDERS = {"crown": _crown, "hull": _rock_hull, "snag": _snag, "cactus": _cactus,
            "palm": _palm}


def build_lod2(species, mb0):
    """LOD2 de la especie a partir de su LOD0 terminado."""
    budget = spec.LOD2_BUDGET[species]
    builder = kl.LOD2_BUILDERS.get(species) or BUILDERS[STRATEGY.get(species, "crown")]
    mb = builder(species, mb0, budget)
    if mb.tri_count() > budget:
        raise RuntimeError(f"{species}: LOD2 de {mb.tri_count()} triángulos > {budget}")
    return mb
