"""LOD2 de larga distancia propios de la selva (kit_jungle.py): lianas, palmas,
bambú y matas cuya silueta destroza la envolvente convexa de kit_lod2. Solo
sólidos convexos cerrados pequeños, con el color medio del LOD0. Importar este
módulo registra los constructores en kit_lib.LOD2_BUILDERS.
"""

import math

from mathutils import Vector

import kit_lib as kl
import kit_lod2 as k2

UP = Vector((0.0, 0.0, 1.0))
GREY = (0.5, 0.5, 0.5)


def _solid_hull(mb, points):
    """Envolvente de unos pocos puntos como sólido cerrado."""
    verts, faces = kl.convex_hull(points, dissolve=False)
    k2._add_solid(mb, verts, faces, GREY)


def _paint(species, mb0, mb, leaf_faces, wood_faces):
    """Color medio de copa y corteza del LOD0 con el gradiente vertical."""
    crown, wood = k2._classes(species, mb0)
    lo, hi = mb.bounds()
    k2._shade_to_mean(mb, leaf_faces, k2._mean_color(mb0, crown), lo.z, hi.z)
    if wood_faces:
        k2._shade_to_mean(mb, wood_faces, k2._mean_color(mb0, wood), lo.z, hi.z, dark=0.85, light=1.05)


def _lod2_heliconia(species, mb0, budget):
    """Envolvente de la mata entera: las brácteas colgantes sobresalen de las
    hojas y fijan el radio, pero a esa distancia todo se lee verde."""
    mb = kl.MeshBuilder()
    k2._add_hull(mb, mb0.verts, budget, GREY)
    _paint(species, mb0, mb, range(0, len(mb.faces)), None)
    return mb


def _parts(mb0, kind):
    return [p for p in mb0.parts if p["kind"] == kind]


def _crown_points(species, mb0):
    crown, _ = k2._classes(species, mb0)
    return [mb0.verts[i] for fi in crown for i in mb0.faces[fi]]


def _farthest(points):
    return max(points, key=lambda p: math.hypot(p.x, p.y)).copy()


def _top_of(points):
    return max(points, key=lambda p: p.z).copy()


def _lod2_liana(species, mb0, budget):
    """Lianas en tetraedros finos (dos por guirnalda) y el follaje de la copa
    en tetraedros invertidos, uno por ramal de hojas."""
    tubes = _parts(mb0, "tube")[:-1]
    hanging = [p for p in tubes if p["path"][-1].z < 0.02 * mb0.target_height]
    loops = sorted((p for p in tubes if p not in hanging), key=lambda p: -math.hypot(*_farthest(p["path"]).xy))
    mb = kl.MeshBuilder()
    for p in loops[:2]:
        low = min(p["path"], key=lambda q: q.z)
        for end in (p["path"][0], p["path"][-1]):
            k2._pyramid(mb, end, low, 2.2 * p["radii"][0], GREY)
    for p in hanging[:5 if len(loops) < 2 else 3]:
        foot = Vector((p["path"][-1].x, p["path"][-1].y, 0.0))
        k2._pyramid(mb, foot, p["path"][0], 2.2 * p["radii"][-1], GREY)
    wood = range(0, len(mb.faces))
    for c in _parts(mb0, "chain")[:(budget - mb.tri_count()) // 4]:
        top, low = c["path"]
        k2._pyramid(mb, top, low, 1.6 * c["radii"][0], GREY)
    _paint(species, mb0, mb, range(len(wood), len(mb.faces)), wood)
    return mb


def _lod2_strangler(species, mb0, budget):
    """Copa en envolvente reducida y celosía en prisma truncado abierto abajo."""
    points = _crown_points(species, mb0)
    mb = kl.MeshBuilder()
    # Las bases planas de la copa dan caras coplanares y aristas abiertas en
    # la envolvente: un desplazamiento mínimo las deshace.
    nudge = 0.002 * mb0.target_height
    k2._add_hull(mb, [p + UP * (nudge * kl.fbm(p * 3.7, 1)) for p in points], budget - 12, GREY)
    leaves = range(0, len(mb.faces))
    feet = [math.hypot(p["path"][0].x, p["path"][0].y) for p in _parts(mb0, "tube")[:8]]
    top = UP * (sum(p.z for p in points) / len(points))
    k2._frustum(mb, Vector((0, 0, 0)), top, 0.8 * sum(feet) / len(feet), 0.03 * mb0.target_height, 4, GREY)
    _paint(species, mb0, mb, leaves, range(len(leaves), len(mb.faces)))
    return mb


def _lod2_acai(species, mb0, budget):
    """Cada corona es una sombrilla (ápice y cuatro puntas de hoja, tres si no
    cabe) y cada estípite una pirámide fina."""
    crowns = [p["path"][0] for p in _parts(mb0, "crown")]
    fronds = _parts(mb0, "frond")
    points = _crown_points(species, mb0)
    stems = [p for p in _parts(mb0, "tube") if p["path"][0].z < 1e-3 * mb0.target_height + 0.05]
    far = _farthest(points)
    mb = kl.MeshBuilder()
    spare = budget - 8 * len(crowns)
    for i, neck in enumerate(crowns):
        mine = [f["path"][3] for f in fronds if (f["path"][0] - neck).length < 1e-3]
        near = [p for p in points if (p - neck).length < 0.3 * mb0.target_height]
        mine.sort(key=lambda p: math.atan2(p.y - neck.y, p.x - neck.x))
        count = 4 if spare >= 2 else 3
        spare -= 2 if count == 4 else 0
        tips = [mine[(k * len(mine)) // count] for k in range(count)]
        if (far - neck).length < 0.3 * mb0.target_height:
            tips[min(range(count), key=lambda k: (tips[k] - far).length)] = far
            far = Vector((1e6, 0, 0))
        _solid_hull(mb, tips + [_top_of(near) if i == 0 else neck + UP * (0.05 * mb0.target_height)])
    leaves = range(0, len(mb.faces))
    for p in stems:
        k2._pyramid(mb, Vector((p["path"][0].x, p["path"][0].y, 0.0)), p["path"][-1], 1.3 * p["radii"][0], GREY)
    _paint(species, mb0, mb, leaves, range(len(leaves), len(mb.faces)))
    return mb


def _star(mb, species, mb0, count):
    """Corona en estrella: un tetraedro por hoja, con la hoja más larga y la
    más alta estiradas hasta la caja del LOD0."""
    points = _crown_points(species, mb0)
    fronds = [[p.copy() for p in f["path"]] for f in _parts(mb0, "frond")[:count]]
    far, top = _farthest(points), _top_of(points)
    min(fronds, key=lambda f: (f[3] - far).length)[3] = far
    apex = max(fronds, key=lambda f: max(f[1].z, f[2].z, f[3].z))
    apex[max(range(1, 4), key=lambda k: apex[k].z)] = top
    for f in fronds:
        k2._add_solid(mb, f, [(0, 1, 2), (0, 1, 3), (1, 2, 3), (2, 0, 3)], GREY)
    return range(0, len(mb.faces))


def _lod2_walking_palm(species, mb0, budget):
    """Estrella de hojas, estípite en pirámide y cono de raíces zancudas."""
    mb = kl.MeshBuilder()
    leaves = _star(mb, species, mb0, (budget - 8) // 4)
    stem, *rest = _parts(mb0, "tube")
    roots = [p for p in rest if p["path"][-1].z < 0.02 * mb0.target_height]
    reach = sum(math.hypot(*p["path"][-1].xy) for p in roots) / len(roots)
    k2._pyramid(mb, Vector((0, 0, 0)), max(p["path"][0].z for p in roots) * UP, reach, GREY)
    k2._pyramid(mb, stem["path"][0], stem["path"][-1], 1.5 * stem["radii"][1], GREY)
    _paint(species, mb0, mb, leaves, range(len(leaves), len(mb.faces)))
    return mb


def _lod2_treefern(species, mb0, budget):
    mb = kl.MeshBuilder()
    leaves = _star(mb, species, mb0, (budget - 4) // 4)
    stem = _parts(mb0, "tube")[0]
    k2._pyramid(mb, Vector((0, 0, 0)), stem["path"][-1], 1.1 * stem["radii"][0], GREY)
    _paint(species, mb0, mb, leaves, range(len(leaves), len(mb.faces)))
    return mb


def _lod2_bamboo(species, mb0, budget):
    """Cañas en tetraedros finos y seis penachos en huso, los más separados."""
    points = _crown_points(species, mb0)
    far, top = _farthest(points), _top_of(points)
    plumes = [p for p in _parts(mb0, "plume")]
    mb = kl.MeshBuilder()
    for i, p in enumerate(plumes[:5]):
        low, mid, tip = (q.copy() for q in p["path"])
        out = (tip - low).normalized()
        ring = k2._ring(mid, out, p["radii"][0], 3, 0.7 * i)
        tip = tip + out * p["radii"][0]
        if i == 0:
            tip = top
        _solid_hull(mb, ring + [low, tip])
    nearest = min(range(5, len(plumes)), key=lambda k: (plumes[k]["path"][2] - far).length)
    culms = [p for p in _parts(mb0, "tube")]
    for k in [nearest] + [q for q in range(4) if q != nearest][:3]:
        path = culms[k]["path"]
        end = far if k == nearest else path[-2]
        k2._pyramid(mb, Vector((path[0].x, path[0].y, 0.0)), end, 2.2 * culms[k]["radii"][0], GREY)
    _paint(species, mb0, mb, range(0, len(mb.faces)), None)
    return mb


def _lod2_deadfall(species, mb0, budget):
    """Tronco en prisma de cuatro caras y cepellón en losa vertical."""
    trunk = _parts(mb0, "log")[0]
    lo, hi = mb0.bounds()
    r0, r1 = trunk["radii"]
    a, b = trunk["path"]
    x0, x1, half = a.x, hi.x, math.sqrt(0.5)
    mb = kl.MeshBuilder()
    ends = [Vector((x, y + s * half * r, z)) for x, y, r in ((x0, a.y, r0), (x1, b.y, r1))
            for z in (0.0, 1.8 * r) for s in (-1, 1)]
    quads = [(0, 1, 3, 2), (4, 5, 7, 6), (0, 1, 5, 4), (2, 3, 7, 6), (0, 2, 6, 4), (1, 3, 7, 5)]
    k2._add_solid(mb, ends, quads, GREY)
    y0, y1 = 0.62 * lo.y, 0.62 * hi.y
    slab = [Vector((x, y, z)) for x in (lo.x, x0 + 0.1) for y, z in ((y0, 0.0), (y1, 0.0), (0.45 * y1, hi.z),
                                                                     (0.45 * y0, 0.92 * hi.z))]
    k2._add_solid(mb, slab, [(0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)],
                  GREY)
    _paint(species, mb0, mb, range(0, len(mb.faces)), None)
    return mb


kl.LOD2_BUILDERS.update({
    "tropical_liana": _lod2_liana,
    "tropical_strangler": _lod2_strangler,
    "tropical_acai": _lod2_acai,
    "tropical_walking_palm": _lod2_walking_palm,
    "tropical_treefern": _lod2_treefern,
    "tropical_heliconia": _lod2_heliconia,
    "tropical_bamboo": _lod2_bamboo,
    "tropical_deadfall": _lod2_deadfall,
})
