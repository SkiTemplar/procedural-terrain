"""Biblioteca común del kit de vegetación y rocas (Blender 5.2, bpy).

Cada especie se construye por código a partir de una semilla fija, así que
volver a ejecutar los scripts regenera los mismos .glb. Reglas del kit:
- Unidades en metros, origen en la base del tronco, Z arriba en Blender
  (el exportador glTF lo convierte a +Y arriba).
- Color plano por vértice (atributo de esquina FLOAT_COLOR, espacio lineal),
  sin texturas ni materiales: el motor multiplica ese color por el tinte de
  la instancia.
- El azar estructural (ramas, alturas) sale de `random.Random(semilla)` y no
  depende del LOD; las irregularidades finas salen de ruido evaluado en la
  posición. Así LOD0 y LOD1 comparten silueta.
- El LOD2 (larga distancia) no lo dibuja el constructor de la especie: lo
  deriva kit_lod2.py del LOD0 ya escalado, así que hereda su caja y su color.
"""

import json
import math
import os
import random
import sys

import bpy
from mathutils import Vector, noise

KIT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_DIR = os.path.normpath(os.path.join(KIT_DIR, "..", ".."))
DEFAULT_OUT_DIR = os.path.join(REPO_DIR, "assets", "models")

VARIANTS = 3
LODS = 3
# Niveles que dibuja el constructor de cada especie; los demás salen de
# kit_lod2.build_lod2 a partir del LOD0.
BUILDER_LODS = 2

# Especificación del kit: rango de altura (m) y presupuesto de triángulos del
# LOD0. La misma tabla vive en tests/model_loader_tests.cpp, que
# comprueba que los .glb exportados la cumplen.
SPECIES = {
    "conifer_spruce": {"height": (12.0, 25.0), "budget": 600},
    "conifer_pine": {"height": (10.0, 20.0), "budget": 600},
    "broadleaf_oak": {"height": (10.0, 18.0), "budget": 600},
    "broadleaf_birch": {"height": (8.0, 15.0), "budget": 600},
    "juniper": {"height": (2.0, 5.0), "budget": 250},
    "shrub_sage": {"height": (0.5, 1.2), "budget": 250},
    "cactus_saguaro": {"height": (3.0, 9.0), "budget": 250},
    "palm": {"height": (8.0, 18.0), "budget": 600},
    "tropical_kapok": {"height": (30.0, 45.0), "budget": 900},
    "tropical_understory": {"height": (6.0, 12.0), "budget": 600},
    "tropical_fern": {"height": (0.6, 1.6), "budget": 250},
    "tropical_canopy": {"height": (20.0, 32.0), "budget": 600},
    "tropical_ipe": {"height": (16.0, 26.0), "budget": 600},
    "dead_snag": {"height": (4.0, 10.0), "budget": 600},
    "boulder": {"height": (0.5, 3.0), "budget": 250},
    "rock_slab": {"height": (0.2, 1.5), "budget": 250},
    # Selva: estratos que faltaban (kit_jungle.py).
    "tropical_liana": {"height": (16.0, 28.0), "budget": 600},
    "tropical_strangler": {"height": (20.0, 34.0), "budget": 900},
    "tropical_acai": {"height": (10.0, 18.0), "budget": 600},
    "tropical_walking_palm": {"height": (10.0, 18.0), "budget": 600},
    "tropical_treefern": {"height": (3.5, 8.0), "budget": 400},
    "tropical_heliconia": {"height": (2.0, 4.5), "budget": 300},
    "tropical_aroid": {"height": (0.8, 2.0), "budget": 250},
    "tropical_bamboo": {"height": (8.0, 16.0), "budget": 600},
    "tropical_deadfall": {"height": (1.0, 3.0), "budget": 400},
    "tropical_waterlily": {"height": (0.15, 0.6), "budget": 300},
    # Islas atlánticas: costa, landa, sotobosque y ribera (kit_atlantic.py).
    "atlantic_windpine": {"height": (5.0, 11.0), "budget": 600},
    "atlantic_beech": {"height": (14.0, 24.0), "budget": 600},
    "atlantic_willow": {"height": (5.0, 10.0), "budget": 600},
    "atlantic_hazel": {"height": (3.0, 6.0), "budget": 400},
    "atlantic_gorse": {"height": (0.8, 2.0), "budget": 250},
    "atlantic_heather": {"height": (0.3, 0.9), "budget": 200},
    "atlantic_bracken": {"height": (0.6, 1.5), "budget": 250},
    "atlantic_marram": {"height": (0.5, 1.2), "budget": 200},
    "atlantic_reed": {"height": (1.2, 2.6), "budget": 250},
    "atlantic_driftwood": {"height": (0.4, 1.5), "budget": 250},
    "atlantic_deadfall": {"height": (0.8, 2.5), "budget": 400},
}

# Constructores de LOD2 propios de una familia (especie → función
# (especie, malla del LOD0, presupuesto) → MeshBuilder). Los registra el módulo
# de la familia cuando ninguna estrategia de kit_lod2 conserva su silueta.
LOD2_BUILDERS = {}

LICENSE = "CC0-1.0 (modelo original generado por script; sin fuentes externas)"


def species_rng(species, variant):
    """Generador determinista por especie y variante (semilla de texto:
    random.Random la convierte con SHA-512, estable entre ejecuciones)."""
    return random.Random(f"pt-kit:{species}:{variant}")


def variant_height(species, variant, rng, spread=(0.22, 0.58, 0.9)):
    """Altura objetivo de la variante: repartida por el rango de la especie
    con una pequeña variación, siempre dentro del rango."""
    lo, hi = SPECIES[species]["height"]
    f = spread[variant] + rng.uniform(-0.04, 0.04)
    return lo + (hi - lo) * min(max(f, 0.05), 0.95)


def lerp(a, b, t):
    return a + (b - a) * t


def clamp01(x):
    return min(max(x, 0.0), 1.0)


def scale_color(c, f):
    return (c[0] * f, c[1] * f, c[2] * f)


def mix_color(a, b, t):
    return (lerp(a[0], b[0], t), lerp(a[1], b[1], t), lerp(a[2], b[2], t))


def fbm(p, octaves=2):
    """Ruido suave en [-1, 1] aproximado, función solo de la posición."""
    total = 0.0
    amp = 1.0
    norm = 0.0
    for _ in range(octaves):
        total += amp * noise.noise(p, noise_basis="PERLIN_ORIGINAL")
        norm += amp
        p = p * 2.03
        amp *= 0.5
    return total / norm


class MeshBuilder:
    """Acumula vértices y caras con color por cara (color plano)."""

    def __init__(self):
        self.verts = []
        self.faces = []
        self.colors = []
        # Esqueleto: un registro por tubo u hoja ({"kind", "path", "radii"}),
        # en las mismas coordenadas que los vértices. No afecta a la malla;
        # lo usa el LOD2.
        self.parts = []

    def vert(self, p):
        self.verts.append(Vector(p))
        return len(self.verts) - 1

    def face(self, idx, color):
        if len(set(idx)) != len(idx):
            raise ValueError(f"cara degenerada {idx}")
        self.faces.append(tuple(idx))
        self.colors.append(tuple(color))

    def tri_count(self):
        return sum(len(f) - 2 for f in self.faces)

    def face_center(self, fi):
        f = self.faces[fi]
        c = Vector((0.0, 0.0, 0.0))
        for i in f:
            c += self.verts[i]
        return c / len(f)

    def face_normal(self, fi):
        f = self.faces[fi]
        a, b, c = (self.verts[i] for i in f[:3])
        n = (b - a).cross(c - a)
        return n.normalized() if n.length > 1e-12 else Vector((0.0, 0.0, 1.0))

    def tone(self, start, amount, freq, offset):
        """Variación de valor por cara (±amount) con ruido en el centroide:
        rompe la uniformidad del color plano sin depender del LOD."""
        for fi in range(start, len(self.faces)):
            n = fbm(self.face_center(fi) * freq + offset, 1)
            self.colors[fi] = scale_color(self.colors[fi], 1.0 + amount * n)

    def shade_vertical(self, start, z_lo, z_hi, dark=0.72, light=1.08, under=0.82):
        """Gradiente de oclusión: la parte baja e interior de una copa recibe
        menos cielo que la alta; las caras que miran abajo, menos todavía."""
        span = max(z_hi - z_lo, 1e-6)
        for fi in range(start, len(self.faces)):
            t = clamp01((self.face_center(fi).z - z_lo) / span)
            f = lerp(dark, light, t)
            if self.face_normal(fi).z < -0.35:
                f *= under
            self.colors[fi] = scale_color(self.colors[fi], f)

    def ground_base(self):
        """Desplaza la malla para que su punto más bajo quede en z = 0."""
        z_min = min(v.z for v in self.verts)
        for v in self.verts:
            v.z -= z_min
        for part in self.parts:
            for p in part["path"]:
                p.z -= z_min

    def fit_height(self, height):
        """Escala uniforme alrededor del origen para que la altura total sea
        la objetivo de la variante (la copa deformada por ruido la desvía)."""
        z_max = max(v.z for v in self.verts)
        f = height / max(z_max, 1e-6)
        for v in self.verts:
            v *= f
        for part in self.parts:
            for p in part["path"]:
                p *= f
            part["radii"] = [r * f for r in part["radii"]]

    def clamp_ground(self, z_floor=0.0):
        for v in self.verts:
            v.z = max(v.z, z_floor)

    def bounds(self):
        lo = Vector((min(v.x for v in self.verts), min(v.y for v in self.verts),
                     min(v.z for v in self.verts)))
        hi = Vector((max(v.x for v in self.verts), max(v.y for v in self.verts),
                     max(v.z for v in self.verts)))
        return lo, hi


# --------------------------------------------------------------------------
# Primitivas
# --------------------------------------------------------------------------

def _any_perpendicular(t):
    ref = Vector((0.0, 0.0, 1.0)) if abs(t.z) < 0.9 else Vector((1.0, 0.0, 0.0))
    return t.cross(ref).normalized()


def transport_frames(path):
    """Marcos de transporte paralelo a lo largo de una polilínea: los anillos
    del tubo no se retuercen al curvarse el eje."""
    tangents = []
    for i in range(len(path)):
        a = path[max(i - 1, 0)]
        b = path[min(i + 1, len(path) - 1)]
        tangents.append((b - a).normalized())
    n = _any_perpendicular(tangents[0])
    frames = []
    for i, t in enumerate(tangents):
        if i > 0:
            n = n - t * n.dot(t)
            n = n.normalized() if n.length > 1e-9 else _any_perpendicular(t)
        frames.append((t, n, t.cross(n)))
    return frames


def tube(mb, path, radii, sides, color_fn, cap_end=False, phase=0.0,
         radial_fn=None):
    """Tubo de `sides` lados a lo largo de `path` (lista de Vector).
    color_fn(segmento, lado) da el color de cada cara; radial_fn(anillo, lado)
    multiplica el radio (estrías, nudos). Devuelve los índices del último
    anillo."""
    frames = transport_frames(path)
    mb.parts.append({"kind": "tube", "path": [Vector(p) for p in path], "radii": list(radii)})
    rings = []
    for i, (p, (t, n, b)) in enumerate(zip(path, frames)):
        ring = []
        for k in range(sides):
            a = phase + 2.0 * math.pi * k / sides
            r = radii[i] * (radial_fn(i, k) if radial_fn else 1.0)
            ring.append(mb.vert(p + (n * math.cos(a) + b * math.sin(a)) * r))
        rings.append(ring)
    for i in range(len(rings) - 1):
        for k in range(sides):
            k1 = (k + 1) % sides
            mb.face((rings[i][k], rings[i][k1], rings[i + 1][k1], rings[i + 1][k]),
                    color_fn(i, k))
    if cap_end:
        mb.face(tuple(rings[-1]), color_fn(len(rings) - 2, 0))
    return rings[-1]


def bezier_path(p0, p1, p2, p3, steps):
    """Curva de Bézier cúbica muestreada en steps+1 puntos."""
    pts = []
    for i in range(steps + 1):
        t = i / steps
        u = 1.0 - t
        pts.append(p0 * (u ** 3) + p1 * (3 * u * u * t) + p2 * (3 * u * t * t)
                   + p3 * (t ** 3))
    return pts


def _icosahedron():
    t = (1.0 + math.sqrt(5.0)) / 2.0
    verts = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t),
             (0, -1, -t), (0, 1, -t), (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    faces = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11),
             (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
             (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9),
             (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    return [Vector(v).normalized() for v in verts], faces


def unit_icosphere(subdiv):
    """Icosfera unitaria: 20 · 4^subdiv triángulos."""
    verts, faces = _icosahedron()
    for _ in range(subdiv):
        cache = {}
        out = []

        def mid(a, b):
            key = (min(a, b), max(a, b))
            if key not in cache:
                verts.append(((verts[a] + verts[b]) * 0.5).normalized())
                cache[key] = len(verts) - 1
            return cache[key]

        for a, b, c in faces:
            ab, bc, ca = mid(a, b), mid(b, c), mid(c, a)
            out += [(a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca)]
        faces = out
    return verts, faces


def unit_ringsphere(segments, rings):
    """Esfera de anillos escalonados (cada anillo girado medio paso): con
    pocos lados se lee facetada, no como una esfera UV. 2·s·(r−1) triángulos."""
    verts = [Vector((0.0, 0.0, 1.0))]
    for r in range(1, rings):
        theta = math.pi * r / rings
        off = 0.5 * (r % 2)
        for s in range(segments):
            phi = 2.0 * math.pi * (s + off) / segments
            verts.append(Vector((math.sin(theta) * math.cos(phi),
                                 math.sin(theta) * math.sin(phi), math.cos(theta))))
    verts.append(Vector((0.0, 0.0, -1.0)))
    bottom = len(verts) - 1
    faces = []

    def ring_idx(r, s):
        return 1 + (r - 1) * segments + (s % segments)

    for s in range(segments):
        faces.append((0, ring_idx(1, s), ring_idx(1, s + 1)))
    # La orientación de cada triángulo la corrige blob() con el centroide.
    for r in range(1, rings - 1):
        for s in range(segments):
            a, b = ring_idx(r, s), ring_idx(r, s + 1)
            c, d = ring_idx(r + 1, s), ring_idx(r + 1, s + 1)
            if r % 2 == 0:
                # Anillo r sin desfase y r+1 adelantado medio paso.
                faces.append((a, c, b))
                faces.append((b, c, d))
            else:
                # Anillo r adelantado medio paso y r+1 sin desfase.
                faces.append((a, c, d))
                faces.append((a, d, b))
    for s in range(segments):
        faces.append((bottom, ring_idx(rings - 1, s + 1), ring_idx(rings - 1, s)))
    return verts, faces


def blob(mb, center, radii, color, offset, lod_shape, lump=0.22, freq=1.6,
         flat_bottom=None):
    """Grupo de follaje: esfera facetada deformada por ruido de baja
    frecuencia (bultos, no pinchos) y con la base aplanada si se pide.
    lod_shape = ("ico", n) o ("ring", segmentos, anillos)."""
    if lod_shape[0] == "ico":
        verts, faces = unit_icosphere(lod_shape[1])
    else:
        verts, faces = unit_ringsphere(lod_shape[1], lod_shape[2])
    center = Vector(center)
    base = len(mb.verts)
    for d in verts:
        r = 1.0 + lump * fbm(d * freq + offset, 2)
        p = Vector((d.x * radii[0], d.y * radii[1], d.z * radii[2])) * r
        if flat_bottom is not None:
            p.z = max(p.z, -radii[2] * flat_bottom)
        mb.vert(center + p)
    for f in faces:
        idx = tuple(base + i for i in f)
        a, b, c = (mb.verts[i] for i in idx)
        n = (b - a).cross(c - a)
        if n.dot((a + b + c) / 3.0 - center) < 0.0:
            idx = (idx[0], idx[2], idx[1])
        mb.face(idx, color)


def convex_hull(points, dissolve=True):
    """Envolvente convexa con bmesh. Devuelve (vértices, caras) con las caras
    casi coplanares fusionadas: facetas grandes de roca partida. Con
    dissolve=False quedan solo triángulos planos (la fusión con tolerancia
    angular deja n-gonos no planos que, al triangularse, pueden compartir
    diagonal con la cara opuesta en sólidos muy aplanados)."""
    import bmesh
    bm = bmesh.new()
    for p in points:
        bm.verts.new(p)
    res = bmesh.ops.convex_hull(bm, input=bm.verts[:], use_existing_faces=False)
    junk = list({g for g in res["geom_interior"] + res["geom_unused"]
                 if isinstance(g, bmesh.types.BMVert)})
    junk.sort(key=lambda v: v.index)
    bmesh.ops.delete(bm, geom=junk, context="VERTS")
    if dissolve:
        bmesh.ops.dissolve_limit(bm, angle_limit=math.radians(7.0), use_dissolve_boundaries=False,
                                 verts=bm.verts[:], edges=bm.edges[:])
    bm.normal_update()
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    bm.verts.index_update()
    verts = [v.co.copy() for v in bm.verts]
    faces = [tuple(v.index for v in f.verts) for f in bm.faces]
    bm.free()
    return verts, faces


def farthest_points(points, count):
    """Muestreo por punto más lejano, determinista: el subconjunto de un LOD1
    de roca conserva la extensión de la silueta del LOD0."""
    # Se fijan el punto más alto y el más bajo: el LOD1 conserva la altura
    # exacta del LOD0 y su escala no cambia al ajustar la altura.
    chosen = [max(range(len(points)), key=lambda i: points[i].z),
              min(range(len(points)), key=lambda i: points[i].z)]
    dist = [min((p - points[chosen[0]]).length, (p - points[chosen[1]]).length)
            for p in points]
    while len(chosen) < min(count, len(points)):
        i = max(range(len(points)), key=lambda j: dist[j])
        chosen.append(i)
        dist = [min(dist[j], (points[j] - points[i]).length) for j in range(len(points))]
    return [points[i] for i in chosen]


# --------------------------------------------------------------------------
# Escena y exportación
# --------------------------------------------------------------------------

def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.context.scene.unit_settings.system = "METRIC"
    bpy.context.scene.unit_settings.scale_length = 1.0


def _split_folded(mb):
    """Caras y colores con los cuadriláteros muy plegados ya partidos en dos
    triángulos. Una cara lleva una sola normal: si el pliegue pasa de 90°, uno
    de sus triángulos queda con la normal al revés. Se parte por la diagonal
    que menos lo dobla y cada mitad recibe la suya."""
    def normal(a, b, c):
        return (mb.verts[b] - mb.verts[a]).cross(mb.verts[c] - mb.verts[a])

    faces, colors = [], []
    for f, color in zip(mb.faces, mb.colors):
        pieces = [f]
        if len(f) == 4:
            a, b, c, d = f
            options = [((a, b, c), (a, c, d)), ((a, b, d), (b, c, d))]
            mean = normal(a, b, c) + normal(a, c, d)
            if any(normal(*t).dot(mean) <= 0.0 for o in options for t in o):
                pieces = max(options, key=lambda o: normal(*o[0]).normalized().dot(
                    normal(*o[1]).normalized()))
        faces += pieces
        colors += [color] * len(pieces)
    return faces, colors


def to_object(mb, name):
    """Crea el objeto de Blender con color de esquina y sombreado plano."""
    faces, colors = _split_folded(mb)
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(v) for v in mb.verts], [], faces)
    if me.validate(verbose=False) or len(me.polygons) != len(faces):
        raise RuntimeError(f"{name}: malla inválida tras validate()")
    attr = me.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
    flat = []
    for poly in me.polygons:
        c = colors[poly.index]
        rgba = (min(c[0], 1.0), min(c[1], 1.0), min(c[2], 1.0), 1.0)
        flat.extend(rgba * poly.loop_total)
    attr.data.foreach_set("color", flat)
    me.color_attributes.active_color = attr
    me.color_attributes.render_color_index = 0
    me.shade_flat()
    obj = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def _gltf_kwargs(path):
    """Opciones del exportador filtradas contra su RNA: si una versión de
    Blender renombra una opción, se avisa en vez de fallar a ciegas."""
    wanted = {
        "filepath": path, "export_format": "GLB", "use_selection": True,
        "export_yup": True, "export_apply": False, "export_normals": True,
        "export_texcoords": False, "export_tangents": False,
        "export_materials": "NONE", "export_vertex_color": "ACTIVE",
        "export_all_vertex_colors": False, "export_attributes": False,
        "export_animations": False, "export_skins": False, "export_morph": False,
        "export_cameras": False, "export_lights": False, "export_extras": False,
    }
    props = bpy.ops.export_scene.gltf.get_rna_type().properties
    known = {p.identifier: p for p in props}
    out = {}
    for key, value in wanted.items():
        if key not in known:
            print(f"AVISO: el exportador glTF no tiene la opción {key}")
            continue
        prop = known[key]
        if prop.type == "ENUM" and prop.enum_items and value not in prop.enum_items:
            raise RuntimeError(f"{key}={value} no existe en este Blender")
        out[key] = value
    return out


def export_glb(objects, path):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    for obj in bpy.context.scene.objects:
        obj.select_set(False)
    for obj in objects:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = objects[0]
    result = bpy.ops.export_scene.gltf(**_gltf_kwargs(path))
    if "FINISHED" not in result:
        raise RuntimeError(f"exportación fallida: {path}")


def clear_objects():
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for me in list(bpy.data.meshes):
        bpy.data.meshes.remove(me)


def _build_lod(species, builder, variant, lod, lod0):
    """Malla de un nivel ya asentada en z = 0 y con su altura final. El LOD2
    sale del LOD0 terminado (misma caja, sin reescalar)."""
    if lod >= BUILDER_LODS:
        import kit_lod2  # import diferido: kit_lod2 depende de este módulo
        return kit_lod2.build_lod2(species, lod0)
    mb = builder(species_rng(species, variant), species, variant, lod)
    mb.ground_base()
    mb.fit_height(mb.target_height)
    return mb


def build_species(species, builder, out_dir):
    """Construye las 3 variantes × 3 LOD de una especie, valida presupuestos y
    altura y exporta un .glb con un nodo por malla (<especie>_v<k>_lod<l>)."""
    import lod2_spec  # sin bpy; vive junto a este módulo
    spec = SPECIES[species]
    lod2_budget = lod2_spec.LOD2_BUDGET[species]
    clear_objects()
    objects = []
    stats = []
    for variant in range(VARIANTS):
        tris = []
        lod0 = None
        for lod in range(LODS):
            mb = _build_lod(species, builder, variant, lod, lod0)
            lod0 = lod0 or mb
            lo, hi = mb.bounds()
            name = f"{species}_v{variant}_lod{lod}"
            objects.append(to_object(mb, name))
            tris.append(mb.tri_count())
            stats.append({"name": name, "tris": mb.tri_count(),
                          "size": [round(hi.x - lo.x, 3), round(hi.z - lo.z, 3),
                                   round(hi.y - lo.y, 3)]})
            h = hi.z - lo.z
            if not spec["height"][0] <= h <= spec["height"][1]:
                raise RuntimeError(f"{name}: altura {h:.2f} m fuera de {spec['height']}")
        if tris[0] > spec["budget"]:
            raise RuntimeError(f"{species} v{variant}: {tris[0]} triángulos > {spec['budget']}")
        ratio = tris[1] / tris[0]
        if not 0.25 <= ratio <= 0.45:
            raise RuntimeError(f"{species} v{variant}: LOD1/LOD0 = {ratio:.2f}")
        if tris[2] > lod2_budget:
            raise RuntimeError(f"{species} v{variant}: LOD2 {tris[2]} triángulos > {lod2_budget}")
    path = os.path.join(out_dir, f"{species}.glb")
    export_glb(objects, path)
    return {"file": f"{species}.glb", "height_m": list(spec["height"]),
            "lod0_budget": spec["budget"], "lod2_budget": lod2_budget,
            "license": LICENSE, "meshes": stats}


def out_dir_from_argv():
    """Carpeta de salida opcional tras `--` en la línea de Blender."""
    if "--" in sys.argv:
        args = sys.argv[sys.argv.index("--") + 1:]
        if args:
            return os.path.abspath(args[0])
    return DEFAULT_OUT_DIR


def write_manifest(out_dir, entries):
    """Fusiona las entradas en manifest.json (orden estable, sin fechas: la
    regeneración produce el mismo fichero)."""
    path = os.path.join(out_dir, "manifest.json")
    data = {"generator": "tools/blender/build_kit.py", "species": {}}
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            data = json.load(f)
    data["species"].update(entries)
    data["blender"] = ".".join(str(x) for x in bpy.app.version)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(data, f, indent=2, sort_keys=True, ensure_ascii=False)
        f.write("\n")


def run_family(builders, out_dir=None):
    """Construye y exporta todas las especies de una familia."""
    if bpy.app.version < (4, 2, 0):
        raise RuntimeError(f"se necesita Blender 4.2 o posterior: {bpy.app.version}")
    out_dir = out_dir or out_dir_from_argv()
    reset_scene()
    entries = {}
    for species, builder in builders.items():
        entries[species] = build_species(species, builder, out_dir)
        for m in entries[species]["meshes"]:
            print(f"{m['name']:<32} {m['tris']:>5} tri  {m['size']}")
    write_manifest(out_dir, entries)
    return entries
