"""Familia atlántica (islas templadas): pino de viento, haya, sauce, avellano,
tojo, brezo, helecho común, barrón, carrizo, madera de deriva y tronco caído.

Las hojas son láminas de una sola capa formadas por triángulos sueltos de tono
propio: la soldadura del motor (render/mesh_weld.h) comparte sus vértices.

Uso: blender --background --factory-startup --python tools/blender/kit_atlantic.py [-- <carpeta>]
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mathutils import Vector  # noqa: E402

import kit_lib as kl  # noqa: E402
import kit_lod2 as k2  # noqa: E402

GOLDEN = 2.39996  # ángulo áureo (rad)

WINDPINE_BARK = (0.38, 0.30, 0.23)
WINDPINE_DEAD = (0.50, 0.46, 0.41)
WINDPINE_NEEDLE = (0.17, 0.34, 0.17)
BEECH_BARK = (0.52, 0.51, 0.49)
BEECH_LEAF = (0.29, 0.53, 0.13)
WILLOW_BARK = (0.41, 0.35, 0.27)
WILLOW_LEAF = (0.34, 0.45, 0.27)
HAZEL_BARK = (0.42, 0.32, 0.22)
HAZEL_LEAF = (0.33, 0.50, 0.14)
GORSE_GREEN = (0.16, 0.30, 0.10)
GORSE_FLOWER = (0.92, 0.80, 0.10)
HEATHER_GREEN = (0.19, 0.28, 0.12)
HEATHER_BLOOMS = [(0.46, 0.16, 0.42), (0.55, 0.20, 0.46), (0.40, 0.15, 0.46)]
BRACKEN_GREEN = (0.23, 0.42, 0.10)
BRACKEN_BROWN = (0.42, 0.30, 0.14)
BRACKEN_STALK = (0.27, 0.33, 0.12)
MARRAM_BASE = (0.58, 0.52, 0.27)
MARRAM_BLADE = (0.40, 0.54, 0.36)
MARRAM_TIP = (0.76, 0.69, 0.38)
MARRAM_SPIKE = (0.92, 0.80, 0.52)
REED_STALK = (0.44, 0.46, 0.20)
REED_LEAF = (0.26, 0.41, 0.15)
REED_PLUME = (0.52, 0.36, 0.25)
CATTAIL = (0.24, 0.12, 0.05)
DRIFT_WOOD = (0.65, 0.61, 0.525)
DEADFALL_BARK = (0.34, 0.26, 0.19)
DEADFALL_WOOD = (0.56, 0.42, 0.26)
DEADFALL_EARTH = (0.26, 0.18, 0.12)
DEADFALL_ROOT = (0.41, 0.31, 0.23)
MOSS = (0.20, 0.34, 0.07)
FERN = (0.21, 0.44, 0.12)


# --------------------------------------------------------------------------
# Piezas comunes
# --------------------------------------------------------------------------

def _offset(rng):
    return Vector((rng.uniform(0, 100), rng.uniform(0, 100), rng.uniform(0, 100)))


def _polar(az, r, z=0.0):
    return Vector((math.cos(az) * r, math.sin(az) * r, z))


def _flat(color):
    return lambda _i, _k: color


def _curve_at(ctrl, t):
    p0, p1, p2, p3 = ctrl
    u = 1.0 - t
    return p0 * u ** 3 + p1 * 3 * u * u * t + p2 * 3 * u * t * t + p3 * t ** 3


def _blade(mb, points, widths, side, colors):
    """Lámina ahusada en triángulos: una fila de dos vértices por punto y el
    último punto como punta. `colors` = (base, punta). 2·filas − 1 triángulos."""
    rows = [(mb.vert(p + side * w), mb.vert(p - side * w))
            for p, w in zip(points[:-1], widths)]
    tip = mb.vert(points[-1])
    n = len(rows)
    for i in range(n - 1):
        (a, b), (c, d) = rows[i], rows[i + 1]
        color = kl.mix_color(colors[0], colors[1], i / n)
        mb.face((a, b, d), color)
        mb.face((a, d, c), kl.scale_color(color, 0.93))
    mb.face((rows[-1][0], rows[-1][1], tip), colors[1])


def _spire(mb, base, apex, radius, color, sides=3, phase=0.0):
    """Pirámide abierta por la base (queda enterrada en la mata)."""
    axis = (apex - base).normalized()
    ring = [mb.vert(p) for p in k2._ring(base, axis, radius, sides, phase)]
    tip = mb.vert(apex)
    for k in range(sides):
        shade = 1.0 if k % 2 == 0 else 0.86
        mb.face((ring[k], ring[(k + 1) % sides], tip), kl.scale_color(color, shade))


def _spindle(mb, p0, p1, radius, sides, color, belly=0.4, phase=0.0, low=None):
    """Huso cerrado con la parte ancha en `belly` y, si se pide, la mitad baja
    de otro color `low`: 2·lados triángulos."""
    axis = (p1 - p0).normalized()
    ring = [mb.vert(p) for p in k2._ring(p0.lerp(p1, belly), axis, radius, sides, phase)]
    foot, head = mb.vert(p0), mb.vert(p1)
    for k in range(sides):
        k1 = (k + 1) % sides
        mb.face((ring[k], ring[k1], head), color)
        mb.face((ring[k1], ring[k], foot), low or kl.scale_color(color, 0.85))


def _clump(mb, center, size, color, off, lod, tips=6, rim1=6, droop=(0.25, 0.0),
           notch=0.8, tilt=0.0, zigzag1=False, dome1=False):
    """Piso de follaje: cúpula aplanada de borde dentado. `size` = (alcance a
    +X, a −X, a ±Y, alto, hundido); `droop` = caída de puntas y muescas en
    fracción del alto; `tilt` = pendiente a lo largo de X. LOD0: 6·tips
    triángulos. LOD1: cono de 2·rim1 (con muescas si `zigzag1`) o, con `dome1`,
    cúpula de tapa plana de 4·rim1 − 2."""
    lee, wind, side, up, down = size
    phase = off.x % math.tau

    def point(a, frac, z):
        d = Vector((math.cos(a), math.sin(a), 0.0))
        r = frac * (1.0 + 0.32 * kl.fbm(d * 1.4 + off, 1))
        x = d.x * (lee if d.x > 0.0 else wind) * r
        return mb.vert(center + Vector((x, d.y * side * r, z + tilt * x)))

    n = 2 * tips if lod == 0 else rim1
    rim = []
    for j in range(n):
        inner = j % 2 == 1 and (lod == 0 or zigzag1)
        rim.append(point(phase + math.tau * j / n, notch if inner else 1.0,
                         -up * droop[1 if inner else 0]))
    dark = kl.scale_color(color, 0.62)
    if lod == 1 and dome1:
        cap = [point(phase + math.tau * (j + 0.5) / n, 0.62, 0.92 * up) for j in range(n)]
        for j in range(n):
            j1 = (j + 1) % n
            mb.face((cap[j], rim[j], rim[j1]), color)
            mb.face((cap[j], rim[j1], cap[j1]), kl.scale_color(color, 0.96))
        for j in range(1, n - 1):
            mb.face((cap[0], cap[j], cap[j + 1]), kl.scale_color(color, 1.08))
    if lod == 0 or not dome1:
        peak = mb.vert(center + Vector((0.12 * (lee - wind), 0.0, up)))
    under = mb.vert(center - Vector((0.0, 0.0, down)))
    if lod == 0:
        mid = [point(phase + math.tau * j / tips, 0.6, 0.72 * up) for j in range(tips)]
        for j in range(tips):
            j1 = (j + 1) % tips
            mb.face((peak, mid[j], mid[j1]), kl.scale_color(color, 1.08))
            mb.face((mid[j], rim[2 * j], rim[2 * j + 1]), color)
            mb.face((mid[j], rim[2 * j + 1], mid[j1]), kl.scale_color(color, 0.94))
            mb.face((mid[j1], rim[2 * j + 1], rim[(2 * j + 2) % n]), color)
    for j in range(n):
        if lod == 1 and not dome1:
            mb.face((peak, rim[j], rim[(j + 1) % n]), color)
        mb.face((under, rim[(j + 1) % n], rim[j]), dark)


def _dome_dirs(count, offset_az, low=0.05):
    """Direcciones repartidas en espiral áurea sobre media esfera, de la cima
    al borde (`low` = seno de la elevación más baja)."""
    out = []
    for i in range(count):
        z = 1.0 - (1.0 - low) * (i + 0.5) / count
        r = math.sqrt(max(0.0, 1.0 - z * z))
        out.append(Vector((math.cos(offset_az + i * GOLDEN) * r,
                           math.sin(offset_az + i * GOLDEN) * r, z)))
    return out


def _center_x(mb):
    """Centra la malla a lo largo de X (piezas tumbadas)."""
    lo, hi = mb.bounds()
    shift = 0.5 * (lo.x + hi.x)
    for v in mb.verts:
        v.x -= shift
    for part in mb.parts:
        for p in part["path"]:
            p.x -= shift


def _mark_group(mb, first_vert, name):
    """Registra los vértices de una pieza para que el LOD2 la envuelva."""
    mb.parts.append({"kind": name, "path": [v.copy() for v in mb.verts[first_vert:]],
                     "radii": []})


# --------------------------------------------------------------------------
# Árboles
# --------------------------------------------------------------------------

# Tres grados de viento: achaparrado y tumbado, bandera clásica de pisos y
# copa doble. Pisos: (altura t en el tronco, avance a +X, desvío Y, tamaño).
WINDPINE_FORMS = [
    {"lean": 0.66, "bend": 0.60, "slope": 0.24, "trunk": 0.042, "dead": 4,
     "pads": [(0.42, 0.10, 0.10, 0.85), (0.52, 0.18, -0.16, 1.0), (0.62, 0.20, 0.15, 1.1),
              (0.72, 0.22, -0.08, 1.2), (0.84, 0.20, 0.12, 1.2), (0.94, 0.16, -0.06, 1.25),
              (1.0, 0.38, 0.04, 1.1), (0.80, 0.52, -0.04, 1.0)]},
    {"lean": 0.28, "bend": 0.30, "slope": 0.10, "trunk": 0.031, "dead": 6,
     "pads": [(0.46, 0.24, 0.05, 0.75), (0.56, 0.16, -0.13, 0.9), (0.64, 0.32, 0.08, 1.0),
              (0.73, 0.14, 0.12, 1.0), (0.80, 0.30, -0.08, 1.1), (0.89, 0.12, -0.06, 1.05),
              (0.95, 0.30, 0.05, 1.1), (1.0, 0.08, 0.0, 0.95)]},
    {"lean": 0.46, "bend": 0.45, "slope": 0.15, "trunk": 0.034, "dead": 5,
     "pads": [(0.50, 0.10, 0.22, 0.9), (0.56, 0.32, 0.18, 0.95), (0.66, 0.12, -0.22, 1.0),
              (0.76, 0.34, -0.16, 1.1), (0.86, 0.12, 0.12, 1.15), (0.92, 0.38, 0.06, 1.15),
              (0.99, 0.08, -0.06, 1.1), (1.0, 0.30, -0.02, 1.05)]},
]


def windpine(rng, species, variant, lod):
    """Pino costero en bandera: tronco vencido hacia +X (sotavento), pisos
    densos y planos barridos al mismo lado y ramas secas a barlovento."""
    form = WINDPINE_FORMS[variant]
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    ctrl = [Vector((0, 0, 0)), Vector((0.02 * h, rng.uniform(-0.03, 0.03) * h, 0.34 * h)),
            Vector((form["bend"] * form["lean"] * h, rng.uniform(-0.05, 0.05) * h, 0.62 * h)),
            Vector((form["lean"] * h, 0.0, 0.80 * h))]
    pads = [{"t": t, "x": x * rng.uniform(0.9, 1.1), "y": y + rng.uniform(-0.02, 0.02),
             "s": s * rng.uniform(0.94, 1.06)} for t, x, y, s in form["pads"]]
    dead = [{"t": 0.34 + 0.5 * i / form["dead"] + rng.uniform(-0.03, 0.03),
             "len": rng.uniform(0.14, 0.26), "y": rng.uniform(-0.7, 0.7),
             "z": rng.uniform(-0.1, 0.5)} for i in range(form["dead"])]

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = form["trunk"] * h
    steps = 6 if lod == 0 else 3
    kl.tube(mb, kl.bezier_path(*ctrl, steps),
            [r0 * (1.45 if i == 0 else 1.0 - 0.72 * i / steps) for i in range(steps + 1)],
            6 if lod == 0 else 4, _flat(WINDPINE_BARK))
    centers = []
    for p in pads:
        start = _curve_at(ctrl, max(p["t"] - 0.12, 0.2))
        c = _curve_at(ctrl, p["t"]) + Vector((p["x"], p["y"], 0.03)) * h
        centers.append((c, p["s"]))
        path = [start, start.lerp(c, 0.55) - Vector((0, 0, 0.02 * h)), c]
        kl.tube(mb, path if lod == 0 else [start, c],
                [r0 * 0.36, r0 * 0.26, r0 * 0.12] if lod == 0 else [r0 * 0.36, r0 * 0.12],
                3, _flat(WINDPINE_BARK))
    for d in dead:
        start = _curve_at(ctrl, d["t"])
        tip = start + Vector((-1.0, d["y"], d["z"])).normalized() * d["len"] * h
        _spire(mb, start, tip, r0 * 0.36, WINDPINE_DEAD)
    mb.tone(0, 0.10, 1.1, off)

    first = len(mb.faces)
    for k, (c, s) in enumerate(centers):
        size = (0.27 * h * s, 0.13 * h * s, 0.155 * h * s, 0.08 * h * s, 0.015 * h)
        _clump(mb, c, size, WINDPINE_NEEDLE, off + Vector((k * 5.3, 0, 0)), lod, tips=7,
               rim1=7, droop=(0.22, 0.0), notch=0.78, tilt=form["slope"])
    mb.shade_vertical(first, 0.45 * h, h, dark=0.92, light=1.25, under=0.95)
    mb.tone(first, 0.10, 0.9, off)
    return mb


# Copa del haya por pisos: (altura, radio del corro, grupos, tamaño).
BEECH_TIERS = [
    [(0.37, 0.115, 4, 0.150), (0.53, 0.120, 4, 0.165), (0.69, 0.085, 3, 0.155), (0.82, 0.0, 1, 0.155)],
    [(0.42, 0.21, 5, 0.170), (0.58, 0.19, 4, 0.195), (0.72, 0.10, 3, 0.185), (0.81, 0.01, 1, 0.180)],
    [(0.36, 0.26, 4, 0.185), (0.50, 0.24, 5, 0.190), (0.66, 0.14, 3, 0.215), (0.76, 0.03, 1, 0.220)],
]


def beech(rng, species, variant, lod):
    """Haya: fuste liso gris plateado con contrafuertes suaves, brazos que
    suben en ángulo cerrado y copa en cúpula alta de pisos horizontales."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    sway = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0.0)) * 0.02 * h
    clumps = []
    for i, (z, radius, count, size) in enumerate(BEECH_TIERS[variant]):
        for k in range(count):
            az = phase + i * 0.8 + k * math.tau / count + rng.uniform(-0.2, 0.2)
            clumps.append({"az": az, "low": i == 0, "size": size * rng.uniform(0.92, 1.08) * h,
                           "c": _polar(az, radius * h * rng.uniform(0.88, 1.12),
                                       (z + rng.uniform(-0.03, 0.03)) * h)})
    limbs = [c for c in clumps if c["low"]]
    starts = [rng.uniform(0.17, 0.28) * h for _ in limbs]

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = (0.021, 0.024, 0.030)[variant] * h
    sides = 8 if lod == 0 else 5
    zs = [0.0, 0.05, 0.2, 0.42, 0.7] if lod == 0 else [0.0, 0.08, 0.7]
    rs = [1.55, 1.08, 0.95, 0.75, 0.35] if lod == 0 else [1.6, 1.0, 0.35]

    def flare(i, k):
        return (1.3 if k % 2 == 0 else 0.86) if i == 0 and lod == 0 else 1.0

    kl.tube(mb, [sway * z + Vector((0, 0, z * h)) for z in zs], [r0 * r for r in rs], sides,
            _flat(BEECH_BARK), radial_fn=flare)
    for c, z in zip(limbs, starts):
        end = c["c"] + Vector((0, 0, 0.02 * h))
        mid = Vector((end.x * 0.5, end.y * 0.5, kl.lerp(z, end.z, 0.6)))
        start = Vector((0, 0, z))
        kl.tube(mb, [start, mid, end] if lod == 0 else [start, end],
                [r0 * 0.5, r0 * 0.36, r0 * 0.18] if lod == 0 else [r0 * 0.5, r0 * 0.18],
                3, _flat(BEECH_BARK))
    mb.tone(0, 0.07, 0.7, off)

    first = len(mb.faces)
    for k, c in enumerate(clumps):
        s = c["size"]
        _clump(mb, c["c"], (s, s, s * 0.95, s * 0.86, s * 0.48), BEECH_LEAF,
               off + Vector((k * 4.7, 0, 0)), lod, tips=6, rim1=4, droop=(0.16, -0.10),
               notch=0.88, dome1=True)
    mb.shade_vertical(first, 0.3 * h, h, dark=0.72, light=1.15, under=0.85)
    mb.tone(first, 0.09, 0.5, off)
    return mb


# Copa del sauce: (acimut en vueltas, distancia, altura, tamaño).
WILLOW_FORMS = [
    {"stems": 3, "splay": 0.20, "strand": 0.22,
     "clumps": [(0.0, 0.0, 0.80, 0.22), (0.05, 0.24, 0.62, 0.21), (0.27, 0.22, 0.68, 0.20),
                (0.50, 0.25, 0.58, 0.21), (0.75, 0.23, 0.65, 0.20)]},
    {"stems": 4, "splay": 0.42, "strand": 0.24,
     "clumps": [(0.0, 0.04, 0.80, 0.26), (0.02, 0.42, 0.60, 0.24), (0.20, 0.33, 0.68, 0.23),
                (0.40, 0.36, 0.62, 0.24), (0.60, 0.46, 0.50, 0.24), (0.82, 0.32, 0.66, 0.23)]},
    {"stems": 4, "splay": 0.30, "strand": 0.34,
     "clumps": [(0.0, 0.06, 0.82, 0.25), (0.08, 0.30, 0.66, 0.24), (0.30, 0.28, 0.72, 0.22),
                (0.52, 0.32, 0.62, 0.24), (0.74, 0.28, 0.70, 0.22), (0.92, 0.38, 0.50, 0.19)]},
]


def _willow_stems(mb, stems, h, r0, lod):
    for s in stems:
        d = _polar(s["az"], 1.0)
        ctrl = [d * 0.035 * h, d * s["reach"] * 0.45 * h + Vector((0, 0, 0.12 * h)),
                d * s["reach"] * 0.85 * h + Vector((0, 0, 0.36 * h)),
                d * s["reach"] * h + Vector((0, 0, s["top"] * h))]
        steps = 3 if lod == 0 else 2
        kl.tube(mb, kl.bezier_path(*ctrl, steps),
                [r0 * s["thick"] * (1.0 - 0.65 * i / steps) for i in range(steps + 1)],
                5 if lod == 0 else 3, _flat(WILLOW_BARK))


def _willow_strands(mb, strands, h, lod):
    """Ramillas colgantes: láminas largas que caen del borde de la copa."""
    for k, s in enumerate(strands):
        if lod == 1 and k % 2:
            continue
        top = s["top"]
        length = min(s["len"], top.z - 0.05 * h)
        out = _polar(s["az"], 0.10 * length)
        side = _polar(s["az"] + math.pi / 2 + s["twist"], 1.0)
        w = 0.026 * h * (1.0 if lod == 0 else 1.6)
        points = [top, top + out - Vector((0, 0, 0.45 * length)), top + out * 0.8 - Vector((0, 0, length))]
        _blade(mb, points, [w * 0.7, w], side,
               (kl.scale_color(WILLOW_LEAF, 0.85), kl.scale_color(WILLOW_LEAF, 1.12)))


def willow(rng, species, variant, lod):
    """Sauce de ribera: varios troncos que se abren desde la cepa y copa ancha
    verde grisácea cuyos grupos se deshacen en ramillas colgantes."""
    form = WILLOW_FORMS[variant]
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    stems = [{"az": phase + i * math.tau / form["stems"] + rng.uniform(-0.25, 0.25),
              "reach": form["splay"] * rng.uniform(0.75, 1.1), "top": rng.uniform(0.58, 0.7),
              "thick": 1.0 if i == 0 else rng.uniform(0.65, 0.85)} for i in range(form["stems"])]
    clumps = [{"c": _polar(phase + turn * math.tau, d * h, z * h), "s": s * h * rng.uniform(0.95, 1.05)}
              for turn, d, z, s in form["clumps"]]
    strands = []
    for c in clumps[1:]:
        out_az = math.atan2(c["c"].y, c["c"].x)
        for k in range(5):
            az = out_az + (k - 2) * 0.62 + rng.uniform(-0.2, 0.2)
            strands.append({"az": az, "twist": rng.uniform(-0.5, 0.5),
                            "len": form["strand"] * h * rng.uniform(0.7, 1.15),
                            "top": c["c"] + _polar(az, c["s"] * rng.uniform(0.7, 0.88), -0.02 * h)})

    mb = kl.MeshBuilder()
    mb.target_height = h
    _willow_stems(mb, stems, h, 0.036 * h, lod)
    mb.tone(0, 0.10, 1.3, off)
    first = len(mb.faces)
    for k, c in enumerate(clumps):
        s = c["s"]
        _clump(mb, c["c"], (s, s, s, s * 0.66, -0.05 * s), WILLOW_LEAF,
               off + Vector((k * 3.9, 0, 0)), lod, tips=7, rim1=8, droop=(0.95, 0.30),
               notch=0.88, zigzag1=True)
    _willow_strands(mb, strands, h, lod)
    mb.shade_vertical(first, 0.25 * h, h, dark=0.74, light=1.12, under=0.8)
    mb.tone(first, 0.09, 0.8, off)
    return mb


# Varas, apertura, tamaño de los grupos y grupos a media vara.
HAZEL_FORMS = [{"rods": 7, "splay": (0.16, 0.30), "leaf": 0.140, "low": 5},
               {"rods": 8, "splay": (0.30, 0.48), "leaf": 0.155, "low": 6},
               {"rods": 9, "splay": (0.10, 0.40), "leaf": 0.150, "low": 4}]


def hazel(rng, species, variant, lod):
    """Avellano: cepa de varas finas y rectas que se abren en abanico, cada
    una con un grupo redondeado de hojas en la punta y otros a media altura."""
    form = HAZEL_FORMS[variant]
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    rods = [{"az": phase + i * GOLDEN + rng.uniform(-0.25, 0.25),
             "reach": rng.uniform(*form["splay"]) * (0.35 if i == 0 else 1.0),
             "top": 0.88 if i == 0 else rng.uniform(0.64, 0.86), "low": rng.uniform(0.0, 0.5),
             "r": form["leaf"] * rng.uniform(0.85, 1.15)} for i in range(form["rods"])]

    mb = kl.MeshBuilder()
    mb.target_height = h
    leaves = []
    for i, r in enumerate(rods):
        d = _polar(r["az"], 1.0)
        base = d * 0.03 * h
        end = d * r["reach"] * h + Vector((0, 0, r["top"] * h))
        mid = base.lerp(end, 0.5) - d * 0.05 * h + Vector((0, 0, 0.03 * h))
        thick = 0.017 * h
        kl.tube(mb, [base, mid, end] if lod == 0 else [base, end],
                [thick, thick * 0.75, thick * 0.4] if lod == 0 else [thick, thick * 0.4],
                3, _flat(HAZEL_BARK), phase=r["az"])
        leaves.append((end, r["r"] * h))
        if 1 <= i <= form["low"]:
            leaves.append((mid.lerp(end, r["low"]) + d * 0.07 * h, r["r"] * 0.85 * h))
    mb.tone(0, 0.10, 1.5, off)

    first = len(mb.faces)
    shape = ("ico", 0) if lod == 0 else ("ring", 4, 2)
    for k, (c, r) in enumerate(leaves):
        kl.blob(mb, c, (r * 1.2, r * 1.08, r * 1.0), HAZEL_LEAF,
                off + Vector((k * 4.1, 0, 0)), shape, lump=0.5, freq=1.3)
    mb.shade_vertical(first, 0.4 * h, h, dark=0.72, light=1.14, under=0.75)
    mb.tone(first, 0.10, 1.1, off)
    return mb


# --------------------------------------------------------------------------
# Matas y herbáceas
# --------------------------------------------------------------------------

GORSE_FLOWER_SIZE = 0.68  # semilargo de la flor en radios del brote
# Lóbulos de la mata: (x, y, radio horizontal, alto) en fracción de la altura.
GORSE_FORMS = [
    [(0.0, 0.0, 0.62, 0.80), (0.62, 0.15, 0.50, 0.58), (-0.55, 0.28, 0.48, 0.62)],
    [(0.0, 0.0, 0.50, 0.84), (0.34, -0.22, 0.40, 0.60)],
    [(-0.10, 0.0, 0.36, 0.86), (0.36, 0.12, 0.34, 0.60), (-0.16, -0.38, 0.30, 0.46)],
]


def gorse(rng, species, variant, lod):
    """Tojo: mata cerrada de brotes espinosos en punta, verde oscuro, cuajada
    de flores amarillas menudas en la mitad exterior de cada brote."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    lobes = [{"c": Vector((x * h, y * h, 0.0)), "r": r * h, "up": up * h, "az": rng.uniform(0, math.tau)}
             for x, y, r, up in GORSE_FORMS[variant]]
    total = sum(lobe["r"] * lobe["up"] for lobe in lobes)
    shoots = 26 if lod == 0 else 10

    mb = kl.MeshBuilder()
    mb.target_height = h
    for li, lobe in enumerate(lobes):
        r, up = lobe["r"], lobe["up"]
        kl.blob(mb, lobe["c"] + Vector((0, 0, 0.42 * up)), (0.78 * r, 0.78 * r, 0.42 * up),
                kl.scale_color(GORSE_GREEN, 0.75), off, ("ring", 6 if lod == 0 else 4, 2), lump=0.2)
        for i, d in enumerate(_dome_dirs(max(2, round(shoots * r * up / total)), lobe["az"])):
            wob = 1.0 + 0.3 * kl.fbm(d * 2.0 + off + Vector((li * 9.1, 0, 0)), 1)
            root = lobe["c"] + Vector((d.x * r * 0.45, d.y * r * 0.45, up * (0.12 + 0.38 * d.z)))
            tip = lobe["c"] + Vector((d.x * r, d.y * r, up * (0.16 + 0.9 * d.z)))
            tip = root + (tip - root) * wob
            fat = 0.32 * r * (1.0 if lod == 0 else 1.45)
            _spire(mb, root, tip, fat, GORSE_GREEN, phase=i * 1.3)
            for k in range(3 if lod == 0 and i % 2 == 0 else 2):
                _gorse_flower(mb, root, tip, d, fat, i + 0.37 * k, k)
    mb.clamp_ground(0.0)
    mb.shade_vertical(0, 0.0, h, dark=0.8, light=1.1, under=0.85)
    mb.tone(0, 0.10, 2.5 / h, off)
    return mb


def _gorse_flower(mb, root, tip, out, fat, turn, k):
    """Flor amariposada: rombo de dos triángulos plegado, pegado al brote y
    orientado hacia fuera de la mata."""
    axis = (tip - root).normalized()
    side = axis.cross(k2._ring(Vector((0, 0, 0)), axis, 1.0, 3, turn * 2.1)[k])
    side = (side + out * 0.6 + Vector((0, 0, 0.45))).normalized()
    t = 0.42 + 0.19 * k
    center = root.lerp(tip, t) + side * fat * (1.12 - t)
    across = side.cross(axis).normalized()
    along = across.cross(side).normalized()
    size = GORSE_FLOWER_SIZE * fat
    ends = [mb.vert(center + along * size - side * 0.15 * size), mb.vert(center - along * size)]
    wings = [mb.vert(center + across * size * s - side * 0.45 * size) for s in (0.8, -0.8)]
    mb.face((ends[1], wings[0], ends[0]), GORSE_FLOWER)
    mb.face((ends[1], ends[0], wings[1]), kl.scale_color(GORSE_FLOWER, 0.88))


# Cojín de brezo: (semiancho X, semiancho Y, alto del borde, barrido a +X).
HEATHER_FORMS = [(1.30, 1.05, 0.52, 0.06), (0.90, 0.86, 0.50, 0.0), (0.62, 0.56, 0.52, 0.18)]


def _leaf_dome(mb, size, color, off, sides):
    """Cúpula abierta por abajo, apoyada en el suelo: 3·lados triángulos."""
    rings = []
    for frac, z in ((0.72, 0.66), (1.0, 0.0)):
        ring = []
        for k in range(sides):
            d = _polar(math.tau * (k + 0.5 * len(rings)) / sides, 1.0)
            r = frac * (1.0 + 0.3 * kl.fbm(d * 1.6 + off, 1))
            ring.append(mb.vert(Vector((d.x * size.x * r, d.y * size.y * r, z * size.z))))
        rings.append(ring)
    top = mb.vert(Vector((0.0, 0.0, size.z)))
    inner, outer = rings
    for k in range(sides):
        k1 = (k + 1) % sides
        mb.face((top, inner[k], inner[k1]), color)
        mb.face((inner[k], outer[k], inner[k1]), kl.scale_color(color, 0.92))
        mb.face((outer[k], outer[k1], inner[k1]), kl.scale_color(color, 0.85))


def heather(rng, species, variant, lod):
    """Brezo: cojín de ramitas erguidas, tallo verde y espiga púrpura, sobre
    un corazón de brotes oscuros; cada variante lleva un malva distinto."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    wide, deep, rim, sweep = HEATHER_FORMS[variant]
    phase = rng.uniform(0, math.tau)
    bloom = HEATHER_BLOOMS[variant]
    sprigs = 28 if lod == 0 else 9

    mb = kl.MeshBuilder()
    mb.target_height = h
    _leaf_dome(mb, Vector((0.72 * wide, 0.72 * deep, 0.62)) * h, HEATHER_GREEN, off,
               8 if lod == 0 else 4)
    for i in range(sprigs):
        f = ((i + 0.3) / sprigs) ** 0.42  # más ramitas hacia el borde
        az = phase + i * GOLDEN
        d = _polar(az, f)
        jitter = kl.fbm(d * 4.0 + off, 1)
        top = kl.lerp(0.95, rim, f ** 2.5) * (1.0 + 0.40 * jitter)
        root = Vector((d.x * wide * 0.66, d.y * deep * 0.66, 0.16 * (1.0 - f ** 4))) * h
        tip = Vector((d.x * wide * 0.98 + sweep * top, d.y * deep * 0.98, top)) * h
        fat = (0.105 if lod == 0 else 0.18) * h * (0.5 + 0.5 * wide)
        color = kl.mix_color(bloom, HEATHER_BLOOMS[1], 0.5 * (i % 2))
        _spindle(mb, root, tip, fat, 3, kl.scale_color(color, 0.9 + 0.1 * (i % 3)), belly=0.42,
                 phase=az, low=HEATHER_GREEN)
    mb.clamp_ground(0.0)
    mb.shade_vertical(0, 0.0, h, dark=0.72, light=1.2, under=0.9)
    mb.tone(0, 0.18, 5.0 / h, off)
    return mb


def _bracken_frond(mb, base, f, h, lod, color):
    """Fronda triangular: peciolo desnudo y limbo de pinnas opuestas, sueltas
    y decrecientes, arqueado hacia fuera. El LOD1 cierra los huecos."""
    out = _polar(f["az"], 1.0)
    side = _polar(f["az"] + math.pi / 2, 1.0)
    reach, rise, droop = f["reach"] * h, f["rise"] * h, f["droop"] * h

    def spine(s):
        return base + out * reach * s ** 1.4 + Vector((0, 0, rise * (1 - (1 - s) ** 1.7) - droop * s ** 3))

    split = 0.40
    bends = [spine(0.0), spine(split), spine(0.72), spine(1.0)]
    kl.tube(mb, bends if lod == 0 else bends[:2], [0.017 * h, 0.011 * h, 0.007 * h, 0.002 * h]
            if lod == 0 else [0.017 * h, 0.010 * h], 3, _flat(color if f["dead"] else BRACKEN_STALK))
    pairs = 8 if lod == 0 else 3
    knots = [kl.lerp(split, 1.0, i / pairs) for i in range(pairs + 1)]
    nodes = [mb.vert(spine(k)) for k in knots]
    for i in range(pairs):
        a, b = mb.verts[nodes[i]], mb.verts[nodes[i + 1]]
        step = b - a
        along = step.normalized()
        length = f["width"] * h * (1.0 - knots[i] + 0.12) / (1.12 - split)
        tint = kl.scale_color(color, 1.0 + 0.16 * i / pairs)
        for sign in (1.0, -1.0):
            axis = (side * sign + along * 0.5).normalized()
            tip = mb.vert(a + axis * length - Vector((0, 0, 0.20 * length)))
            shade = tint if sign > 0 else kl.scale_color(tint, 0.86)
            if lod == 0:
                belly = a + axis * length * 0.42
                high = mb.vert(belly + step * 0.72 - Vector((0, 0, 0.09 * length)))
                if i < 3:  # las pinnas basales, las más anchas, van plegadas
                    low = mb.vert(belly - step * 0.42 - Vector((0, 0, 0.09 * length)))
                    _oriented(mb, (nodes[i], low, tip), sign, shade)
                _oriented(mb, (nodes[i], tip, high), sign, kl.scale_color(shade, 1.14))
            else:
                _oriented(mb, (nodes[i], tip, nodes[i + 1]), sign, shade)


def _oriented(mb, idx, sign, color):
    """Cara con la normal hacia arriba a ambos lados del raquis."""
    mb.face(idx if sign < 0 else (idx[0], idx[2], idx[1]), color)


# (frondes, secas, alcance, subida, caída, semiancho del limbo)
BRACKEN_FORMS = [(6, 1, 1.15, 1.10, 0.45, 0.52), (6, 1, 0.72, 1.15, 0.12, 0.47),
                 (6, 2, 0.62, 1.25, 0.40, 0.42)]


def bracken(rng, species, variant, lod):
    """Helecho común: frondes triangulares sueltas sobre peciolos largos que
    salen del suelo, no en roseta cerrada; alguna ya parda."""
    count, dead, reach, rise, droop, width = BRACKEN_FORMS[variant]
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    fronds = []
    for i in range(count):
        is_dead = i >= count - dead
        size = rng.uniform(0.62, 0.75) if is_dead else 1.0 if i == 0 else rng.uniform(0.72, 0.98)
        fronds.append({"az": phase + i * GOLDEN + rng.uniform(-0.2, 0.2), "dead": is_dead,
                       "root": _polar(rng.uniform(0, math.tau), rng.uniform(0.02, 0.12) * h),
                       "reach": reach * size * rng.uniform(0.85, 1.15), "rise": rise * size,
                       "droop": droop * size * (2.0 if is_dead else 1.0), "width": width * size})
    mb = kl.MeshBuilder()
    mb.target_height = h
    for f in fronds:
        _bracken_frond(mb, f["root"], f, h, lod, BRACKEN_BROWN if f["dead"] else BRACKEN_GREEN)
    mb.shade_vertical(0, 0.0, h, dark=0.72, light=1.12, under=0.95)
    mb.tone(0, 0.10, 2.0 / h, off)
    return mb


# (apertura de las hojas, caída de la punta, barrido a +X, espigas)
MARRAM_FORMS = [(0.85, 0.50, 0.10, 2), (0.55, 0.28, 0.0, 3), (0.60, 0.40, 0.42, 3)]


def marram(rng, species, variant, lod):
    """Barrón de duna: penacho de hojas finas y tiesas que se arquean en la
    punta, verde azulado con puntas pajizas, y espigas crema por encima."""
    spread, droop, sweep, spikes = MARRAM_FORMS[variant]
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    ears = [{"az": rng.uniform(0, math.tau), "lean": rng.uniform(0.08, 0.2),
             "top": 1.0 - 0.09 * i} for i in range(spikes)]
    leaves = [{"az": phase + i * GOLDEN + rng.uniform(-0.2, 0.2), "f": (i + 0.5) / 34,
               "len": rng.uniform(0.72, 1.0), "twist": rng.uniform(-0.9, 0.9)} for i in range(34)]
    mb = kl.MeshBuilder()
    mb.target_height = h
    for leaf in leaves[::1 if lod == 0 else 2]:
        out = _polar(leaf["az"], 1.0)
        reach = spread * (0.25 + 0.75 * leaf["f"]) * leaf["len"]
        rise = 0.86 * leaf["len"] * (1.0 - 0.35 * leaf["f"])
        points = []
        for s in (0.0, 0.4, 0.75, 1.0) if lod == 0 else (0.0, 0.6, 1.0):
            points.append((out * (0.07 + reach * s ** 1.5) + Vector((sweep * s * s, 0.0, 0.0))
                           + Vector((0, 0, rise * s - droop * leaf["f"] * s ** 4))) * h)
        w = 0.021 * h * (1.0 if lod == 0 else 1.7)
        side = _polar(leaf["az"] + math.pi / 2 + leaf["twist"], 1.0)
        tip = MARRAM_TIP if leaf["f"] > 0.55 else kl.mix_color(MARRAM_BLADE, MARRAM_TIP, 0.35)
        _blade(mb, points, [w, w * 1.05, w * 0.7], side,
               (kl.mix_color(MARRAM_BASE, MARRAM_BLADE, 0.6), tip))
    for ear in ears:
        lean = _polar(ear["az"], ear["lean"]) + Vector((0.45 * sweep, 0.0, 0.0))
        foot = lean * 0.15 * h
        top = (lean + Vector((0, 0, ear["top"]))) * h
        neck = foot.lerp(top, 0.72)
        _blade(mb, [foot, foot.lerp(top, 0.5), neck + (top - neck) * 0.3], [0.010 * h, 0.009 * h],
               _polar(ear["az"] + 0.8, 1.0), (MARRAM_BLADE, MARRAM_SPIKE))
        _spindle(mb, neck, top, 0.028 * h, 3, MARRAM_SPIKE, belly=0.4, phase=ear["az"])
    mb.clamp_ground(0.0)
    mb.shade_vertical(0, 0.0, h, dark=0.72, light=1.1, under=1.0)
    mb.tone(0, 0.12, 5.0 / h, off)
    return mb


# (tallos de carrizo, tallos de espadaña, radio del rodal, inclinación)
REED_FORMS = [(2, 5, 0.17, 0.08), (7, 1, 0.20, 0.10), (5, 3, 0.24, 0.05)]


def _reed_stem(mb, s, h, lod):
    """Tallo de carrizo: caña fina, hojas largas que se abren y caen a media
    altura y penacho pardo vencido en la punta."""
    foot, top = s["foot"] * h, s["top"] * h
    kl.tube(mb, [foot, top], [0.011 * h, 0.006 * h], 3, _flat(REED_STALK))
    for k, leaf in enumerate(s["leaves"][:3 if lod == 0 else 2]):
        start = foot.lerp(top, 0.25 + 0.2 * k)
        out = _polar(leaf["az"], leaf["len"] * h)
        points = [start, start + out * 0.5 + Vector((0, 0, 0.20 * h)), start + out + Vector((0, 0, 0.13 * h))]
        w = 0.020 * h * (1.0 if lod == 0 else 1.5)
        _blade(mb, points, [w * 0.7, w], _polar(leaf["az"] + math.pi / 2 + leaf["twist"], 1.0),
               (REED_LEAF, kl.scale_color(REED_LEAF, 1.3)))
    bend = _polar(s["leaves"][0]["az"], 0.05 * h)
    neck = foot.lerp(top, 0.94)
    _spindle(mb, neck, top + bend + Vector((0, 0, 0.17 * h)), 0.030 * h, 3, REED_PLUME, belly=0.4)
    if lod == 0:  # mechones que cuelgan hacia el mismo lado
        for k, (reach, rise) in enumerate(((2.0, 0.09), (1.3, 0.13))):
            swing = Vector((-bend.y, bend.x, 0.0)) * (0.5 - k)
            _spire(mb, neck.lerp(top, k), top + bend * reach + swing + Vector((0, 0, rise * h)),
                   0.017 * h, kl.scale_color(REED_PLUME, 1.15 - 0.3 * k))


def _cattail_stem(mb, s, h, lod):
    """Espadaña: maza cilíndrica parda bajo una punta fina y hojas de cinta
    casi verticales desde la base."""
    foot, top = s["foot"] * h, s["top"] * h
    tip = top + (top - foot).normalized() * 0.20 * h
    kl.tube(mb, [foot, top], [0.012 * h, 0.009 * h], 3, _flat(REED_STALK))
    if lod == 0:
        axis = (top - foot).normalized()
        low, high = top, top + axis * 0.13 * h
        rings = [[mb.vert(p) for p in k2._ring(c, axis, 0.026 * h, 4, 0.4)] for c in (low, high)]
        ends = (mb.vert(low - axis * 0.012 * h), mb.vert(high + axis * 0.012 * h))
        _spire(mb, high, tip, 0.007 * h, REED_STALK)
        for k in range(4):
            k1 = (k + 1) % 4
            shade = kl.scale_color(CATTAIL, 1.0 if k % 2 else 1.35)
            mb.face((rings[0][k], rings[0][k1], rings[1][k1], rings[1][k]), shade)
            mb.face((rings[0][k1], rings[0][k], ends[0]), CATTAIL)
            mb.face((rings[1][k], rings[1][k1], ends[1]), kl.scale_color(CATTAIL, 1.5))
    else:
        _spindle(mb, top, tip, 0.032 * h, 3, CATTAIL, belly=0.5)
    for leaf in s["leaves"][:2 if lod == 0 else 1]:
        out = _polar(leaf["az"], leaf["len"] * 0.6 * h)
        rise = 0.72 * (top.z - foot.z) * leaf["tall"]
        w = 0.020 * h * (1.0 if lod == 0 else 1.5)
        points = [foot, foot + out * 0.35 + Vector((0, 0, rise * 0.6)), foot + out * 0.65
                  + Vector((0, 0, rise)), foot + out * 1.3 + Vector((0, 0, rise * 1.02))]
        _blade(mb, points if lod == 0 else [points[0], points[1], points[3]], [w, w, w * 0.8],
               _polar(leaf["az"] + math.pi / 2 + leaf["twist"], 1.0),
               (kl.scale_color(REED_LEAF, 0.9), kl.scale_color(REED_LEAF, 1.25)))


def reed(rng, species, variant, lod):
    """Rodal de orilla: carrizo (penachos pardos) y espadaña (mazas), en
    proporción distinta según la variante."""
    reeds, cattails, radius, lean = REED_FORMS[variant]
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    stems = []
    for i in range(reeds + cattails):
        f = math.sqrt((i + 0.2) / (reeds + cattails))
        foot = _polar(phase + i * GOLDEN, radius * f)
        tilt = _polar(phase + i * GOLDEN + rng.uniform(-0.5, 0.5), lean * rng.uniform(0.5, 1.5))
        is_reed = i % 2 == 0 and i // 2 < reeds or i >= 2 * cattails
        tall = 0.80 if i == 0 else rng.uniform(0.56, 0.76)
        turn = rng.uniform(0, math.tau)
        stems.append({"foot": foot, "reed": is_reed, "top": foot + tilt + Vector((0, 0, tall)),
                      "leaves": [{"az": turn + k * GOLDEN, "len": rng.uniform(0.2, 0.32),
                                  "twist": rng.uniform(-0.6, 0.6), "tall": rng.uniform(0.9, 1.2)}
                                 for k in range(3)]})
    mb = kl.MeshBuilder()
    mb.target_height = h
    for i, s in enumerate(stems):
        if lod == 1 and i % 2:
            continue
        (_reed_stem if s["reed"] else _cattail_stem)(mb, s, h, lod)
    mb.clamp_ground(0.0)
    mb.shade_vertical(0, 0.0, h, dark=0.72, light=1.08, under=0.9)
    mb.tone(0, 0.10, 4.0 / h, off)
    return mb


# --------------------------------------------------------------------------
# Madera caída
# --------------------------------------------------------------------------

# Eje principal en fracción de la altura (el largo sale de la forma), raíces en
# el extremo −X y ramas: (posición, acimut del corte, largo, avance a +X, codo).
DRIFT_FORMS = [
    {"axis": [(-2.5, -0.2, 0.42), (-1.2, 0.75, 0.30), (0.6, -0.75, 0.20), (2.6, -0.35, 0.34)],
     "radius": 0.23, "roots": 5, "root_len": 0.70,
     "limbs": [(0.42, 0.10, 2.0, 1.4, 0.22), (0.60, 1.6, 0.62, 0.6, -0.15),
               (0.78, 3.0, 0.8, 1.0, 0.15), (0.88, 1.2, 0.45, 0.8, 0.1)]},
    {"axis": [(-1.2, 0.0, 0.46), (-0.3, 0.30, 0.56), (0.5, -0.45, 0.16), (1.8, 0.25, 0.14)],
     "radius": 0.25, "roots": 8, "root_len": 0.80,
     "limbs": [(0.55, 2.2, 0.70, 0.7, 0.2), (0.75, 0.5, 0.75, 1.0, -0.2)]},
    {"axis": [(-1.75, 0.25, 0.14), (-0.75, -0.55, 0.40), (0.35, 0.65, 0.80), (1.6, -0.1, 0.10)],
     "radius": 0.15, "roots": 4, "root_len": 0.42,
     "limbs": [(0.36, 2.7, 0.95, 0.5, 0.25), (0.50, 1.3, 0.55, 0.5, -0.25),
               (0.64, 0.3, 1.0, 0.8, 0.22), (0.80, 1.8, 0.50, 0.9, 0.15)]},
]


def _limb(mb, start, end, radius, sag, color, sides=3, lod=0):
    """Rama o raíz rota con codo: dos tramos y corte plano en el LOD0 (los
    lados alternan tono, como la veta); en el LOD1, codo y punta."""
    mid = start.lerp(end, 0.55) + sag

    def grain(_i, k):
        return kl.scale_color(color, 1.06 if k % 2 == 0 else 0.86)

    if lod == 1:
        last = kl.tube(mb, [start, mid], [radius, radius * 0.7], 3, grain)
        tip = mb.vert(end)
        for k in range(3):
            mb.face((last[k], last[(k + 1) % 3], tip), color)
        return
    last = kl.tube(mb, [start, mid, end], [radius, radius * 0.72, radius * 0.34], sides, grain)
    mb.face(tuple(last), kl.scale_color(color, 0.8))


def _drift_log(mb, ctrl, r0, twist, lod):
    """Tronco pulido con dos nervios que giran a lo largo del eje y la base
    ensanchada."""
    steps, sides = (7, 6) if lod == 0 else (4, 4)

    def ridge(i, k):
        if lod == 1:
            return 1.0
        return 1.0 + 0.27 * math.cos(2 * math.tau * k / sides + twist * i)

    def grain(i, k):
        return kl.scale_color(DRIFT_WOOD, (1.10, 0.90, 1.0)[(k + i // 3) % 3])

    radii = [r0 * (1.3 if i == 0 else 1.0 - 0.66 * i / steps) for i in range(steps + 1)]
    last = kl.tube(mb, kl.bezier_path(*ctrl, steps), radii, sides, grain, radial_fn=ridge)
    mb.face(tuple(last), kl.scale_color(DRIFT_WOOD, 0.75))
    mb.face(tuple(reversed(range(sides))), kl.scale_color(DRIFT_WOOD, 0.75))
    _mark_group(mb, 0, "log")


def driftwood(rng, species, variant, lod):
    """Madera de deriva: tronco retorcido y pulido, gris blanqueado, con
    ramas rotas y raíces lavadas en un extremo. Tumbado a lo largo de X."""
    form = DRIFT_FORMS[variant]
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    ctrl = [Vector(p) * h for p in form["axis"]]
    roots = [{"a": i * math.tau / form["roots"] + rng.uniform(-0.3, 0.3),
              "len": form["root_len"] * rng.uniform(0.7, 1.2), "back": rng.uniform(0.2, 0.9),
              "sag": rng.uniform(-0.14, 0.14)} for i in range(form["roots"])]
    twist = rng.uniform(0.6, 0.9)

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = form["radius"] * h
    _drift_log(mb, ctrl, r0, twist, lod)
    for r in roots:
        d = Vector((-r["back"], math.cos(r["a"]), math.sin(r["a"]))).normalized()
        end = ctrl[0] + d * r["len"] * h
        end.z = max(end.z, 0.03 * h)
        start = ctrl[0] + Vector((0.12 * h, 0, 0)) + d * r0 * 0.3
        if lod == 0:
            _limb(mb, start, end, r0 * 0.46, Vector((0.0, r["sag"], abs(r["sag"]))) * h, DRIFT_WOOD)
        else:
            _spire(mb, start, end, r0 * 0.5, DRIFT_WOOD)
    for t, a, length, forward, bend in form["limbs"]:
        start = _curve_at(ctrl, t)
        d = Vector((forward, math.cos(a), math.sin(a))).normalized()
        end = start + d * length * h
        end.z = max(end.z, 0.04 * h)
        sag = Vector((-bend * d.y, bend * d.x, 0.03)) * 0.6 * length * h
        _limb(mb, start, end, r0 * (1.0 - 0.6 * t) * 0.78, sag, DRIFT_WOOD, 4, lod)
    mb.clamp_ground(0.0)
    mb.shade_vertical(0, 0.0, h, dark=0.92, light=1.06, under=0.92)
    mb.tone(0, 0.06, 2.2 / h, off)
    _center_x(mb)
    return mb


# Tronco caído: largo (en alturas), radio, altura de la punta, muñones de rama,
# largo de los muñones, helechos (posición) y musgo (normal mínima hacia arriba).
DEADFALL_FORMS = [
    {"length": 4.9, "radius": 0.29, "end": 0.22, "stubs": 6, "stub": 0.42, "ferns": (0.40, 0.70),
     "moss": 0.15},
    {"length": 4.1, "radius": 0.21, "end": 0.14, "stubs": 9, "stub": 0.55, "ferns": (0.32,),
     "moss": 0.40},
    {"length": 3.6, "radius": 0.17, "end": 0.26, "stubs": 9, "stub": 0.66, "ferns": (0.24, 0.55),
     "moss": 0.55},
]


def _root_plate(mb, center, h, roots, lod):
    """Cepellón: disco de tierra casi vertical con las raíces en estrella."""
    first = len(mb.verts)
    n = 9 if lod == 0 else 6
    rim = []
    for k in range(n):
        a = math.tau * k / n
        r = 0.36 * h * (1.0 + 0.45 * kl.fbm(Vector((math.cos(a), math.sin(a), h)) * 1.3, 1))
        rim.append(mb.vert(center + Vector((0.05 * h * (k % 2), math.cos(a) * r, math.sin(a) * r))))
    face = mb.vert(center - Vector((0.13 * h, 0, 0)))
    back = mb.vert(center + Vector((0.30 * h, 0, 0)))
    for k in range(n):
        k1 = (k + 1) % n
        mb.face((face, rim[k1], rim[k]), DEADFALL_EARTH)
        mb.face((back, rim[k], rim[k1]), kl.scale_color(DEADFALL_EARTH, 0.8))
    for r in roots:
        d = Vector((-0.30, math.cos(r["a"]), math.sin(r["a"])))
        start = center + d * 0.10 * h
        end = center + Vector((d.x * r["bend"], d.y, d.z)) * r["len"] * h
        end.z = max(end.z, 0.0)
        if lod == 0:
            sag = Vector((-0.09, r["sag"] * -d.z, r["sag"] * d.y)) * h
            _limb(mb, start, end, 0.062 * h, sag, DEADFALL_ROOT)
        else:
            _spire(mb, start, end, 0.062 * h, DEADFALL_ROOT)
    _mark_group(mb, first, "plate")


def _small_fern(mb, base, size, phase, lod):
    count = 5 if lod == 0 else 3
    for i in range(count):
        az = phase + i * math.tau / count
        out = _polar(az, size)
        points = [base, base + out * 0.45 + Vector((0, 0, 0.62 * size)),
                  base + out * 1.10 + Vector((0, 0, 0.42 * size))]
        _blade(mb, points, [0.05 * size, 0.22 * size], _polar(az + math.pi / 2, 1.0),
               (kl.scale_color(FERN, 0.85), kl.scale_color(FERN, 1.15)))


def _moss_top(mb, end, threshold, off, h):
    """Musgo sobre las caras del fuste que miran al cielo, con borde irregular."""
    for fi in range(end):
        n = kl.fbm(mb.face_center(fi) * (1.6 / h) + off, 1)
        if mb.face_normal(fi).z > threshold + 0.45 * n:
            mb.colors[fi] = kl.scale_color(MOSS, 1.0 + 0.3 * n)


def _fallen_trunk(mb, ctrl, r0, form, off, h, lod):
    """Fuste de corteza oscura acabado en astillas claras, con musgo encima."""
    steps, sides = (6, 7) if lod == 0 else (2, 5)
    last = kl.tube(mb, kl.bezier_path(*ctrl, steps),
                   [r0 * (1.15 if i == 0 else 1.0 - 0.42 * i / steps) for i in range(steps + 1)],
                   sides, lambda _i, k: kl.scale_color(DEADFALL_BARK, 1.12 if k % 2 else 0.9))
    bark_faces = len(mb.faces)
    # Rotura: los vértices del último anillo se adelantan alternos en astillas.
    if lod == 0:
        for k, vi in enumerate(last):
            mb.verts[vi].x += r0 * (0.75 if k % 2 == 0 else -0.25)
    heart = mb.vert(ctrl[3] - Vector((0.15 * r0, 0, 0)))
    for k in range(sides):
        mb.face((last[k], last[(k + 1) % sides], heart), kl.scale_color(DEADFALL_WOOD, 1.0 - 0.2 * (k % 2)))
    _mark_group(mb, 0, "log")
    _moss_top(mb, bark_faces, form["moss"], off, h)


def deadfall(rng, species, variant, lod):
    """Conífera arrancada por el viento: cepellón en pie en −X, fuste apoyado
    en la punta con muñones de ramas, musgo por encima y algún helecho."""
    form = DEADFALL_FORMS[variant]
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    length = form["length"] * h * rng.uniform(0.97, 1.03)
    plate = Vector((-0.5 * length, 0.0, 0.47 * h))
    tip = Vector((0.5 * length, rng.uniform(-0.2, 0.2) * h, form["end"] * h))
    roots = [{"a": i * math.tau / 7 + rng.uniform(-0.25, 0.25), "len": rng.uniform(0.42, 0.62),
              "bend": rng.uniform(0.3, 1.8), "sag": rng.uniform(-0.12, 0.12)} for i in range(7)]
    roots[2].update(a=math.pi / 2 + 0.15, len=0.56)  # la raíz alta fija la altura
    stubs = [{"t": 0.24 + 0.70 * (i + rng.uniform(0.1, 0.9)) / form["stubs"],
              "a": (0.35 + 1.1 * (i % 3)) + rng.uniform(-0.3, 0.3),
              "len": form["stub"] * rng.uniform(0.6, 1.2), "lean": rng.uniform(0.3, 0.9),
              "sag": rng.uniform(-0.12, 0.02)} for i in range(form["stubs"])]

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = form["radius"] * h
    ctrl = [plate, plate.lerp(tip, 0.33) + Vector((0, 0.16 * h, 0.03 * h)),
            plate.lerp(tip, 0.66) + Vector((0, -0.14 * h, -0.04 * h)), tip]
    _fallen_trunk(mb, ctrl, r0, form, off, h, lod)
    for s in stubs:
        start = _curve_at(ctrl, s["t"])
        d = Vector((s["lean"], math.cos(s["a"]), math.sin(s["a"]))).normalized()
        end = start + d * (s["len"] * h + 0.6 * r0)
        end.z = min(max(end.z, 0.02 * h), 0.9 * h)
        radius = r0 * (1.0 - 0.42 * s["t"]) * 0.34
        if lod == 0:
            _limb(mb, start, end, radius, Vector((0, 0, s["sag"] * h)), DEADFALL_ROOT)
        else:
            _spire(mb, start, end, radius * 1.1, DEADFALL_ROOT)
        _mark_group(mb, len(mb.verts) - 1, "tip")
    _root_plate(mb, plate, h, roots, lod)
    for k, t in enumerate(form["ferns"]):
        base = _curve_at(ctrl, t) + Vector((0, 0, 0.8 * r0 * (1.0 - 0.42 * t)))
        _small_fern(mb, base, 0.36 * h, off.y + k, lod)
    mb.clamp_ground(0.0)
    mb.shade_vertical(0, 0.0, h, dark=0.78, light=1.15, under=0.8)
    mb.tone(0, 0.10, 3.0 / h, off)
    _center_x(mb)
    return mb


# --------------------------------------------------------------------------
# LOD2 propios
# --------------------------------------------------------------------------

GRAY = (0.5, 0.5, 0.5)
PYRAMID_FACES = [(0, 1, 2), (0, 1, 3), (1, 2, 3), (2, 0, 3)]


def _group_points(mb0, kind):
    """Vértices de una pieza del LOD0, recortados al suelo como la malla."""
    return [Vector((p.x, p.y, max(p.z, 0.0)))
            for part in mb0.parts if part["kind"] == kind for p in part["path"]]


def _ground_pyramid(mb, foot, apex, radius, phase=0.0):
    """Pirámide de 4 triángulos con la base apoyada en z = 0."""
    base = [Vector((foot.x, foot.y, 0.0)) + _polar(phase + math.tau * k / 3, radius) for k in range(3)]
    return k2._add_solid(mb, base + [apex.copy()], PYRAMID_FACES, GRAY)


def _shade_whole(mb, mb0):
    lo, hi = mb0.bounds()
    k2._shade_to_mean(mb, range(len(mb.faces)), k2._mean_color(mb0, range(len(mb0.faces))),
                      lo.z, hi.z, dark=0.82, light=1.08, under=0.85)


def _limb_pyramid(mb, trunk, apex, radius):
    """Pirámide desde el punto más cercano del eje del tronco hasta la punta."""
    base = min(trunk["path"], key=lambda p: (p - apex).length)
    first = len(mb.verts)
    k2._pyramid(mb, base, apex.copy(), radius, GRAY)
    for v in mb.verts[first:]:
        v.z = max(v.z, 0.0)


def _driftwood_lod2(species, mb0, budget):
    """Tronco como envolvente de 8 triángulos y las dos puntas que definen la
    caja (la más alta y la más alejada del eje) como pirámides."""
    mb = kl.MeshBuilder()
    lowest = min(mb0.verts, key=lambda v: v.z)
    k2._add_hull(mb, _group_points(mb0, "log") + [lowest.copy()], budget - 8, GRAY)
    trunk = k2._tubes(mb0)[0]
    for apex in (max(mb0.verts, key=lambda v: v.z), max(mb0.verts, key=k2._radial)):
        _limb_pyramid(mb, trunk, apex, trunk["radii"][0] * 0.5)
    _shade_whole(mb, mb0)
    return mb


def _deadfall_lod2(species, mb0, budget):
    """Fuste (8 triángulos), cepellón (12) y el muñón más alto (4)."""
    mb = kl.MeshBuilder()
    k2._add_hull(mb, _group_points(mb0, "log"), 8, GRAY)
    k2._add_hull(mb, _group_points(mb0, "plate"), budget - 12, GRAY)
    trunk = k2._tubes(mb0)[0]
    apex = max(_group_points(mb0, "tip"), key=lambda v: v.z)
    _limb_pyramid(mb, trunk, apex, trunk["radii"][-1] * 0.6)
    _shade_whole(mb, mb0)
    return mb


def _tuft_lod2(species, mb0, budget):
    """Mata de tallos: una pirámide de base ancha por punta destacada (la más
    alta, la más alejada del eje y las más separadas de ellas)."""
    tips = [max(mb0.verts, key=lambda v: v.z), max(mb0.verts, key=k2._radial)]
    z_mid = 0.45 * tips[0].z
    pool = [v for v in mb0.verts if v.z > z_mid]
    while len(tips) < budget // 4:
        tips.append(max(pool, key=lambda v: min((v - t).length for t in tips)))
    radius = 0.30 * k2._radial(tips[1])
    mb = kl.MeshBuilder()
    for k, tip in enumerate(tips):
        _ground_pyramid(mb, Vector((tip.x, tip.y, 0.0)) * 0.25, tip, radius, phase=0.7 * k)
    _shade_whole(mb, mb0)
    return mb


def _stemmed_lod2(stem_count, stem_scale):
    """Copa en envolvente y `stem_count` pies en pirámide desde la cepa:
    conserva el abanico de los pies múltiples y el tronco vencido."""
    def build(species, mb0, budget):
        crown, wood = k2._classes(species, mb0)
        points = [mb0.verts[i] for fi in crown for i in mb0.faces[fi]]
        mb = kl.MeshBuilder()
        c0, c1 = k2._add_hull(mb, points, budget - 4 * stem_count, GRAY)
        z_lo, z_hi = min(p.z for p in points), max(p.z for p in points)
        k2._shade_to_mean(mb, range(c0, c1), k2._mean_color(mb0, crown), z_lo, z_hi)
        stems = [t for t in k2._tubes(mb0) if t["path"][0].z < 0.05 * z_hi]
        stems.sort(key=lambda t: math.atan2(t["path"][-1].y, t["path"][-1].x))
        for k in range(stem_count):
            stem = stems[k * len(stems) // stem_count]
            _ground_pyramid(mb, stem["path"][0], stem["path"][-1], stem["radii"][0] * stem_scale)
        k2._shade_to_mean(mb, range(c1, len(mb.faces)), k2._mean_color(mb0, wood), 0.0, z_hi,
                          dark=0.85, light=1.05)
        return mb
    return build


kl.LOD2_BUILDERS["atlantic_driftwood"] = _driftwood_lod2
kl.LOD2_BUILDERS["atlantic_deadfall"] = _deadfall_lod2
kl.LOD2_BUILDERS["atlantic_marram"] = _tuft_lod2
kl.LOD2_BUILDERS["atlantic_reed"] = _tuft_lod2
kl.LOD2_BUILDERS["atlantic_windpine"] = _stemmed_lod2(1, k2.TRUNK_SCALE)
kl.LOD2_BUILDERS["atlantic_willow"] = _stemmed_lod2(3, 1.3)
kl.LOD2_BUILDERS["atlantic_hazel"] = _stemmed_lod2(3, 1.6)

BUILDERS = {
    "atlantic_windpine": windpine,
    "atlantic_beech": beech,
    "atlantic_willow": willow,
    "atlantic_hazel": hazel,
    "atlantic_gorse": gorse,
    "atlantic_heather": heather,
    "atlantic_bracken": bracken,
    "atlantic_marram": marram,
    "atlantic_reed": reed,
    "atlantic_driftwood": driftwood,
    "atlantic_deadfall": deadfall,
}

if __name__ == "__main__":
    kl.run_family(BUILDERS)
