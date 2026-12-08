"""Familia tropical: palmera, ceiba emergente, árbol de dosel, árbol en flor,
árbol de sotobosque y helecho.

Uso: blender --background --factory-startup --python tools/blender/kit_tropical.py [-- <carpeta>]
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mathutils import Vector  # noqa: E402

import kit_lib as kl  # noqa: E402

PALM_TRUNK = (0.40, 0.33, 0.24)
PALM_FROND = (0.22, 0.42, 0.13)
PALM_SHAFT = (0.30, 0.36, 0.17)
COCONUT = (0.28, 0.20, 0.10)
KAPOK_BARK = (0.55, 0.53, 0.47)
KAPOK_LEAF = (0.15, 0.33, 0.12)
UNDER_LEAF = (0.22, 0.47, 0.13)
UNDER_BARK = (0.36, 0.31, 0.25)
FERN_FROND = (0.17, 0.42, 0.13)
CANOPY_BARK = (0.33, 0.27, 0.21)
# El dosel de una selva mezcla muchas especies: cada variante es una hoja
# distinta (verde botella, verde medio y verde oliva de brote nuevo).
CANOPY_LEAVES = [(0.09, 0.23, 0.10), (0.14, 0.31, 0.11), (0.22, 0.34, 0.11)]
IPE_BARK = (0.42, 0.38, 0.33)
# Árbol en flor (floración masiva sin hojas): guayacán amarillo, lapacho
# rosado y jacarandá lila.
IPE_BLOOMS = [(0.86, 0.66, 0.10), (0.80, 0.40, 0.55), (0.56, 0.40, 0.74)]


def _offset(rng):
    return Vector((rng.uniform(0, 100), rng.uniform(0, 100), rng.uniform(0, 100)))


def _frond(mb, top, az, elev, length, droop, width, segments, zigzag, color=PALM_FROND):
    """Hoja pinnada arqueada: nervio central y dos bordes plegados en V (la
    quilla da volumen con una sola capa de caras). Con zigzag los bordes
    alternan anchura y se leen los foliolos."""
    dh = Vector((math.cos(az), math.sin(az), 0.0))
    side = Vector((-dh.y, dh.x, 0.0))

    def center(s):
        return (top + dh * (math.cos(elev) * length * s)
                + Vector((0, 0, math.sin(elev) * length * s - droop * length * 0.55 * s * s)))

    rows = []
    for j in range(segments):
        s = j / segments
        w = width * (0.15 + 0.85 * math.sin(math.pi * min(s + 0.12, 1.0)) ** 0.6)
        if zigzag and j % 2:
            w *= 0.7
        c = center(s)
        keel = Vector((0, 0, -0.35 * w))
        rows.append((mb.vert(c + side * w + keel), mb.vert(c), mb.vert(c - side * w + keel)))
    tip = mb.vert(center(1.0))
    for j in range(segments - 1):
        l0, m0, r0 = rows[j]
        l1, m1, r1 = rows[j + 1]
        tint = kl.scale_color(color, 1.0 + 0.12 * j / segments)
        mb.face((m0, l0, l1, m1), tint)
        mb.face((m0, m1, r1, r0), kl.scale_color(tint, 0.85))
    l0, m0, r0 = rows[-1]
    mb.face((m0, l0, tip), color)
    mb.face((m0, tip, r0), kl.scale_color(color, 0.85))
    # Esqueleto para el LOD2: inserción, bordes plegados a media hoja y punta.
    w = width * math.sin(math.pi * 0.62) ** 0.6
    keel = Vector((0, 0, -0.35 * w))
    mid = center(0.5)
    mb.parts.append({"kind": "frond", "radii": [],
                     "path": [top.copy(), mid + side * w + keel, mid - side * w + keel,
                              center(1.0)]})


def palm(rng, species, variant, lod):
    """Cocotero: estípite fino y curvado con anillos y corona de hojas
    pinnadas arqueadas que cuelgan por su peso."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    lean_az = rng.uniform(0, math.tau)
    lean = rng.uniform(0.08, 0.18) * h
    fronds = [{"az": i * 2.39996 + rng.uniform(-0.25, 0.25),
               "elev": math.radians(55.0 - 70.0 * i / 8 + rng.uniform(-8, 8)),
               "len": rng.uniform(0.28, 0.36) * h, "droop": rng.uniform(0.6, 1.0)}
              for i in range(9)]
    nuts = [rng.uniform(0, math.tau) for _ in range(3)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    d = Vector((math.cos(lean_az), math.sin(lean_az), 0.0))
    ctrl = [Vector((0, 0, 0)), d * lean * 0.1 + Vector((0, 0, 0.35 * h)),
            d * lean * 0.6 + Vector((0, 0, 0.7 * h)), d * lean + Vector((0, 0, 0.88 * h))]
    steps = 8 if lod == 0 else 4
    r0 = 0.022 * h
    path = kl.bezier_path(*ctrl, steps)
    radii = [r0 * (1.5 if i == 0 else 1.0 - 0.25 * i / steps) for i in range(steps + 1)]
    kl.tube(mb, path, radii, 6 if lod == 0 else 4,
            lambda i, k: kl.scale_color(PALM_TRUNK, 1.0 if i % 2 == 0 else 0.82))
    top = ctrl[3]
    shaft = ("ring", 6, 3) if lod == 0 else ("ring", 4, 2)
    kl.blob(mb, top + Vector((0, 0, 0.02 * h)), (0.05 * h, 0.05 * h, 0.06 * h), PALM_SHAFT,
            off, shaft, lump=0.1)
    if lod == 0:
        for a in nuts:
            c = top + Vector((math.cos(a), math.sin(a), 0.0)) * 0.045 * h - Vector((0, 0, 0.02 * h))
            kl.blob(mb, c, (0.018 * h,) * 3, COCONUT, off, ("ring", 4, 2), lump=0.0)
    first = len(mb.faces)
    for f in fronds:
        _frond(mb, top + Vector((0, 0, 0.04 * h)), f["az"], f["elev"], f["len"], f["droop"],
               0.07 * h, 5 if lod == 0 else 2, lod == 0)
    mb.tone(0, 0.06, 1.0, off)
    mb.shade_vertical(first, 0.6 * h, h, dark=0.8, light=1.08, under=0.9)
    return mb


def _buttress(mb, d, r0, reach, height, thick, lod):
    """Contrafuerte tabular de la ceiba: aleta radial fina y cóncava."""
    a = d * r0 * 0.85
    b = d * (r0 + reach)
    c = d * (r0 + reach * 0.32) + Vector((0, 0, height * 0.3))
    top = d * r0 * 0.85 + Vector((0, 0, height))
    if lod == 1:
        mb.face((mb.vert(a), mb.vert(b), mb.vert(c), mb.vert(top)), KAPOK_BARK)
        return
    s = Vector((-d.y, d.x, 0.0))
    widths = [thick, thick * 0.35, thick * 0.6, thick]
    pts = [a, b, c, top]
    plus = [mb.vert(p + s * w * 0.5) for p, w in zip(pts, widths)]
    minus = [mb.vert(p - s * w * 0.5) for p, w in zip(pts, widths)]
    mb.face(tuple(plus), KAPOK_BARK)
    mb.face(tuple(reversed(minus)), KAPOK_BARK)
    mb.face((plus[1], minus[1], minus[2], plus[2]), kl.scale_color(KAPOK_BARK, 0.9))
    mb.face((plus[2], minus[2], minus[3], plus[3]), kl.scale_color(KAPOK_BARK, 0.9))


def kapok(rng, species, variant, lod):
    """Ceiba emergente: contrafuertes tabulares en la base, fuste recto y
    claro sin ramas hasta arriba, y copa en parasol ancha y plana sobre
    ramas casi horizontales."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    fins = [{"az": phase + i * math.tau / 5 + rng.uniform(-0.3, 0.3),
             "reach": rng.uniform(0.07, 0.11), "h": rng.uniform(0.08, 0.13)} for i in range(5)]
    branches = [{"z": rng.uniform(0.62, 0.72), "az": phase + 0.3 + i * math.tau / 6 + rng.uniform(-0.3, 0.3),
                 "reach": rng.uniform(0.2, 0.3), "rise": rng.uniform(0.04, 0.1),
                 "pad": rng.uniform(0.85, 1.1)} for i in range(6)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = 0.024 * h
    steps = 4 if lod == 0 else 2
    trunk_top = 0.74 * h
    path = [Vector((0, 0, trunk_top * i / steps)) for i in range(steps + 1)]
    radii = [r0 * (1.0 - 0.4 * i / steps) for i in range(steps + 1)]
    kl.tube(mb, path, radii, 8 if lod == 0 else 5, lambda i, k: KAPOK_BARK)
    for f in fins:
        d = Vector((math.cos(f["az"]), math.sin(f["az"]), 0.0))
        _buttress(mb, d, r0, f["reach"] * h, f["h"] * h, 0.3 * r0, lod)
    ends = []
    for b in branches:
        d = Vector((math.cos(b["az"]), math.sin(b["az"]), 0.0))
        start = Vector((0, 0, b["z"] * h))
        reach, rise = b["reach"] * h, b["rise"] * h
        ctrl = [start, start + d * 0.4 * reach + Vector((0, 0, 0.2 * rise)),
                start + d * 0.8 * reach + Vector((0, 0, 0.8 * rise)),
                start + d * reach + Vector((0, 0, rise))]
        rad = [0.35 * r0, 0.22 * r0, 0.12 * r0] if lod == 0 else [0.35 * r0, 0.12 * r0]
        kl.tube(mb, kl.bezier_path(*ctrl, 2 if lod == 0 else 1), rad, 4 if lod == 0 else 3,
                lambda i, k: KAPOK_BARK)
        ends.append(ctrl[3])
    mb.tone(0, 0.08, 0.4, off)

    first = len(mb.faces)
    shape = ("ico", 1) if lod == 0 else ("ring", 6, 3)
    kl.blob(mb, Vector((0, 0, trunk_top + 0.03 * h)), (0.15 * h, 0.15 * h, 0.05 * h), KAPOK_LEAF,
            off, shape, lump=0.25, flat_bottom=0.5)
    for k, (e, b) in enumerate(zip(ends, branches)):
        s = b["pad"]
        kl.blob(mb, e + Vector((0, 0, 0.025 * h)), (0.13 * h * s, 0.12 * h * s, 0.045 * h * s),
                KAPOK_LEAF, off + Vector((k * 6.1, 0, 0)), shape, lump=0.28, flat_bottom=0.5)
    mb.shade_vertical(first, 0.6 * h, 0.85 * h, dark=0.72, light=1.12, under=0.72)
    mb.tone(first, 0.07, 0.3, off)
    return mb


def _dome_tree(rng, species, variant, lod, bark, leaf, bole, spread, flare):
    """Árbol de fuste recto y limpio con la copa arriba: se abre en cuatro
    brazos ascendentes y la copa es una cúpula de grupos de follaje de base
    plana. `bole` es la fracción de altura sin ramas, `spread` el semiancho
    de la copa y `flare` el ensanche de la base del tronco."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    trunk_h = bole * h * rng.uniform(0.94, 1.06)
    r0 = 0.022 * h
    tilt = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0.0)) * 0.025 * h
    phase = rng.uniform(0, math.tau)
    limbs = [{"az": phase + i * math.pi / 2 + rng.uniform(-0.3, 0.3),
              "reach": rng.uniform(0.75, 1.0) * spread, "z": rng.uniform(0.04, 0.10)}
             for i in range(4)]
    periph = [{"az": phase + 0.6 + k * math.tau / 5 + rng.uniform(-0.25, 0.25),
               "d": rng.uniform(0.8, 1.05), "dz": rng.uniform(-0.05, 0.05),
               "r": rng.uniform(0.62, 0.8) * spread} for k in range(5)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    top = tilt + Vector((0.0, 0.0, trunk_h))
    if lod == 0:
        path = [Vector((0, 0, 0)), tilt * 0.1 + Vector((0, 0, trunk_h * 0.12)), top]
        radii = [r0 * flare, r0 * 1.0, r0 * 0.7]
    else:
        path = [Vector((0, 0, 0)), top]
        radii = [r0 * (0.5 + 0.5 * flare), r0 * 0.7]
    kl.tube(mb, path, radii, 7 if lod == 0 else 5, lambda i, k: bark)
    crown_z = trunk_h + 0.5 * (h - trunk_h)
    for limb in limbs:
        d = Vector((math.cos(limb["az"]), math.sin(limb["az"]), 0.0))
        end = d * limb["reach"] * h + Vector((0.0, 0.0, crown_z + limb["z"] * h))
        ctrl = [top, top + d * 0.03 * h + Vector((0, 0, 0.06 * h)),
                end - d * 0.04 * h - Vector((0, 0, 0.05 * h)), end]
        limb_r = [r0 * 0.5, r0 * 0.34, r0 * 0.2] if lod == 0 else [r0 * 0.5, r0 * 0.2]
        kl.tube(mb, kl.bezier_path(*ctrl, 2 if lod == 0 else 1), limb_r,
                4 if lod == 0 else 3, lambda i, k: bark)
    mb.tone(0, 0.10, 0.8, off)

    shape = ("ico", 1) if lod == 0 else ("ring", 6, 3)
    first = len(mb.faces)
    c = tilt + Vector((0.0, 0.0, crown_z))
    half_h = 0.5 * (h - trunk_h)
    kl.blob(mb, c + Vector((0, 0, 0.25 * half_h)), (spread * h, 0.96 * spread * h, 0.8 * half_h),
            leaf, off, shape, lump=0.24, flat_bottom=0.5)
    for k, p in enumerate(periph):
        d = Vector((math.cos(p["az"]), math.sin(p["az"]), 0.0))
        pc = c + d * spread * h * p["d"] + Vector((0.0, 0.0, p["dz"] * h))
        r = p["r"] * h
        kl.blob(mb, pc, (r, r * 0.95, min(r * 0.7, 0.75 * half_h)), leaf,
                off + Vector((0, k * 5.1, 0)), shape, lump=0.27, flat_bottom=0.5)
    mb.shade_vertical(first, trunk_h, h, dark=0.66, light=1.12, under=0.7)
    mb.tone(first, 0.08, 0.5, off)
    return mb


def canopy(rng, species, variant, lod):
    """Árbol del dosel cerrado: fuste limpio con aletones en la base y copa
    densa en cúpula. Cada variante lleva una hoja de otro verde."""
    return _dome_tree(rng, species, variant, lod, CANOPY_BARK, CANOPY_LEAVES[variant],
                      bole=0.55, spread=0.2, flare=1.9)


def ipe(rng, species, variant, lod):
    """Árbol en flor: copa más abierta y ligera, entera del color de la
    floración (amarilla, rosa o lila según la variante)."""
    return _dome_tree(rng, species, variant, lod, IPE_BARK, IPE_BLOOMS[variant],
                      bole=0.5, spread=0.17, flare=1.3)


def _tier(mb, center, radius, lobes, phase, h, off, lod):
    """Piso de copa en parasol con el borde lobulado y caído (hojas grandes
    que cuelgan en la punta), con cara inferior oscura."""
    top = mb.vert(center + Vector((0, 0, 0.06 * h)))
    under = mb.vert(center - Vector((0, 0, 0.02 * h)))
    rim, mid = [], []
    for j in range(2 * lobes):
        a = phase + math.pi * j / lobes
        d = Vector((math.cos(a), math.sin(a), 0.0))
        lobe = j % 2 == 0
        wobble = 1.0 + 0.15 * kl.fbm(d * 1.5 + off + center * 0.1, 1)
        r = radius * (1.0 if lobe else 0.72) * wobble
        z = -0.05 * h if lobe else -0.02 * h
        rim.append(mb.vert(center + d * r + Vector((0, 0, z))))
        if lod == 0:
            mid.append(mb.vert(center + d * r * 0.5 + Vector((0, 0, 0.035 * h))))
    n = 2 * lobes
    for j in range(n):
        j1 = (j + 1) % n
        if lod == 0:
            mb.face((top, mid[j], mid[j1]), kl.scale_color(UNDER_LEAF, 1.08))
            mb.face((mid[j], rim[j], rim[j1], mid[j1]), UNDER_LEAF)
        else:
            mb.face((top, rim[j], rim[j1]), UNDER_LEAF)
        mb.face((under, rim[j1], rim[j]), kl.scale_color(UNDER_LEAF, 0.55))


def understory(rng, species, variant, lod):
    """Árbol de sotobosque de hoja ancha (tipo Cecropia): fuste fino que se
    abre en candelabro de pocas ramas ascendentes, cada una rematada por una
    roseta de hojas grandes y caídas. Bajo el dosel la luz llega de arriba y
    la copa se reparte en pisos sueltos en vez de una bola cerrada."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    lean = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0.0)) * 0.04 * h
    fork = rng.uniform(0.5, 0.6)
    phase = rng.uniform(0, math.tau)
    arms = [{"az": phase + i * math.tau / 4 + rng.uniform(-0.35, 0.35),
             "reach": rng.uniform(0.16, 0.26), "top": rng.uniform(0.72, 0.88),
             "r": rng.uniform(0.13, 0.17), "phase": rng.uniform(0, math.tau)}
            for i in range(4)]
    crown_phase = rng.uniform(0, math.tau)

    mb = kl.MeshBuilder()
    mb.target_height = h
    steps = 4 if lod == 0 else 2
    r0 = 0.022 * h
    base = Vector((0, 0, 0))
    fork_pt = lean + Vector((0, 0, fork * h))
    path = [base.lerp(fork_pt, i / steps) for i in range(steps + 1)]
    radii = [r0 * (1.3 if i == 0 else 1.0 - 0.3 * i / steps) for i in range(steps + 1)]
    kl.tube(mb, path, radii, 5 if lod == 0 else 3, lambda i, k: UNDER_BARK)
    rosettes = [(fork_pt + Vector((0, 0, 0.42 * h)), 0.17 * h, crown_phase)]
    kl.tube(mb, [fork_pt, rosettes[0][0]], [r0 * 0.6, r0 * 0.4], 4 if lod == 0 else 3,
            lambda i, k: UNDER_BARK)
    for a in arms:
        d = Vector((math.cos(a["az"]), math.sin(a["az"]), 0.0))
        end = d * a["reach"] * h + Vector((0, 0, a["top"] * h))
        ctrl = [fork_pt, fork_pt + d * 0.6 * a["reach"] * h + Vector((0, 0, 0.03 * h)),
                end - Vector((0, 0, 0.1 * h)), end]
        kl.tube(mb, kl.bezier_path(*ctrl, 2 if lod == 0 else 1),
                [r0 * 0.55, r0 * 0.4, r0 * 0.3] if lod == 0 else [r0 * 0.55, r0 * 0.3],
                4 if lod == 0 else 3, lambda i, k: UNDER_BARK)
        rosettes.append((end, a["r"] * h, a["phase"]))
    first = len(mb.faces)
    for center, radius, ph in rosettes:
        _tier(mb, center, radius, 7 if lod == 0 else 4, ph, h, off, lod)
    mb.tone(first, 0.07, 0.8, off)
    return mb


def fern(rng, species, variant, lod):
    """Helecho de suelo de selva: roseta de frondes largas que salen casi a
    ras de tierra, suben y se arquean hasta colgar por la punta. Más ancho
    que alto: es lo que tapa el suelo bajo el dosel."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    count = 9 if lod == 0 else 6
    phase = rng.uniform(0, math.tau)
    fronds = [{"az": phase + i * math.tau / count + rng.uniform(-0.25, 0.25),
               "elev": math.radians(rng.uniform(48.0, 72.0)),
               "len": rng.uniform(1.25, 1.6) * h, "droop": rng.uniform(1.0, 1.35)}
              for i in range(count)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    base = Vector((0, 0, 0.04 * h))
    for f in fronds:
        _frond(mb, base, f["az"], f["elev"], f["len"], f["droop"], 0.2 * h,
               5 if lod == 0 else 3, lod == 0, FERN_FROND)
    mb.tone(0, 0.08, 1.2, off)
    mb.shade_vertical(0, 0.0, h, dark=0.7, light=1.1, under=0.85)
    return mb


BUILDERS = {
    "tropical_fern": fern,
    "palm": palm,
    "tropical_kapok": kapok,
    "tropical_canopy": canopy,
    "tropical_ipe": ipe,
    "tropical_understory": understory,
}

if __name__ == "__main__":
    kl.run_family(BUILDERS)
