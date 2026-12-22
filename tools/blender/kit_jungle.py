"""Familia de selva amazónica: estratos que no cubre kit_tropical.py (lianas y
epífitas, matapalo, palmeras de sotobosque, helecho arborescente, matas de
hoja ancha, guadua, tronco caído y victoria regia).

Uso: blender --background --factory-startup --python tools/blender/kit_jungle.py [-- <carpeta>]

Las hojas son láminas de una sola capa plegadas en V. Todo el azar estructural
se saca del generador antes de ramificar por LOD: el LOD1 dibuja las mismas
piezas con menos segmentos o una de cada dos hojas, algo mayores.
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mathutils import Vector  # noqa: E402

import kit_jungle_lod2  # noqa: E402,F401  (registra los LOD2 de la familia)
import kit_lib as kl  # noqa: E402
import kit_lod2 as k2  # noqa: E402
from kit_tropical import _offset  # noqa: E402

UP = Vector((0.0, 0.0, 1.0))
GOLDEN = 2.39996

LIANA_WOOD = [(0.30, 0.22, 0.15), (0.38, 0.30, 0.21), (0.24, 0.19, 0.14)]
LIANA_LEAVES = [(0.13, 0.36, 0.09), (0.20, 0.44, 0.10), (0.09, 0.28, 0.11)]
BROMELIAD = [(0.24, 0.46, 0.17), (0.34, 0.45, 0.14)]
BROMELIAD_SPIKE = (0.80, 0.09, 0.07)
EPIPHYTE_FERN = (0.25, 0.50, 0.12)
STRANGLER_ROOT = (0.47, 0.41, 0.33)
STRANGLER_LEAVES = [(0.08, 0.26, 0.10), (0.12, 0.30, 0.08), (0.07, 0.23, 0.12)]
ACAI_STEM = (0.44, 0.41, 0.35)
ACAI_SHAFT = (0.42, 0.46, 0.12)
ACAI_SHAFT_LOW = (0.62, 0.36, 0.10)
ACAI_FROND = [(0.17, 0.41, 0.14), (0.22, 0.45, 0.12), (0.14, 0.36, 0.15)]
ACAI_FRUIT = (0.14, 0.05, 0.17)
WALKING_STEM = (0.43, 0.38, 0.30)
WALKING_ROOT = (0.38, 0.23, 0.14)
WALKING_ROOT_TIP = (0.62, 0.42, 0.24)
WALKING_SHAFT = (0.23, 0.42, 0.20)
WALKING_LEAF = [(0.12, 0.37, 0.15), (0.17, 0.42, 0.12), (0.10, 0.32, 0.16)]
TREEFERN_STEM = (0.15, 0.10, 0.07)
TREEFERN_FROND = [(0.21, 0.48, 0.11), (0.16, 0.42, 0.14), (0.26, 0.50, 0.10)]
TREEFERN_DEAD = (0.36, 0.23, 0.11)
TREEFERN_CROZIER = (0.40, 0.46, 0.14)
HELICONIA_LEAF = [(0.19, 0.47, 0.10), (0.13, 0.40, 0.11), (0.24, 0.50, 0.09)]
HELICONIA_STALK = (0.33, 0.50, 0.16)
HELICONIA_BRACT = [(0.82, 0.10, 0.04), (0.88, 0.26, 0.03), (0.78, 0.06, 0.08)]
AROID_LEAF = [(0.05, 0.24, 0.09), (0.07, 0.29, 0.08), (0.09, 0.30, 0.13)]
AROID_RIB = (0.42, 0.58, 0.26)
AROID_STALK = (0.20, 0.38, 0.13)
BAMBOO_CULM = [(0.26, 0.46, 0.09), (0.38, 0.49, 0.10), (0.18, 0.40, 0.12)]
BAMBOO_NODE = (0.60, 0.66, 0.44)
BAMBOO_LEAF = [(0.27, 0.50, 0.12), (0.33, 0.50, 0.11), (0.20, 0.44, 0.13)]
BAMBOO_SHOOT = (0.38, 0.27, 0.14)
LOG_BARK = (0.26, 0.18, 0.12)
LOG_WOOD = (0.50, 0.34, 0.18)
LOG_MOSS = (0.20, 0.36, 0.07)
LOG_SOIL = (0.30, 0.15, 0.08)
FUNGUS = [(0.86, 0.52, 0.16), (0.84, 0.74, 0.55), (0.80, 0.34, 0.10)]
SEEDLING = (0.27, 0.55, 0.12)
LILY_PAD = (0.19, 0.44, 0.13)
LILY_RIM = (0.47, 0.16, 0.13)
LILY_FLOWERS = [(0.90, 0.86, 0.80), (0.88, 0.45, 0.58), (0.90, 0.70, 0.74)]
LILY_HEART = (0.85, 0.55, 0.12)


# --------------------------------------------------------------------------
# Piezas comunes
# --------------------------------------------------------------------------

def _dir(az):
    return Vector((math.cos(az), math.sin(az), 0.0))


def _right(az):
    """Lateral derecho de una hoja que apunta al acimut `az`."""
    return Vector((math.sin(az), -math.cos(az), 0.0))


def _polar(az, dist, z):
    return Vector((math.cos(az) * dist, math.sin(az) * dist, z))


def _side_of(along):
    s = along.cross(UP)
    return s.normalized() if s.length > 1e-4 else Vector((1.0, 0.0, 0.0))


def _arc(base, az, elev, length, droop, steps):
    """Nervio de una hoja que sale con elevación `elev` y cae por su peso."""
    d = _dir(az)
    out = []
    for i in range(steps + 1):
        s = i / steps
        rise = math.sin(elev) * s - 0.55 * droop * s * s
        out.append(base + d * (math.cos(elev) * length * s) + UP * (length * rise))
    return out


def _leaf(mb, base, along, length, width, color, fold=0.3, widest=0.4):
    """Hoja rómbica plegada en V por el nervio: 2 triángulos."""
    side = _side_of(along)
    normal = side.cross(along)
    mid = base + along * (length * widest) + normal * (fold * width)
    b, t = mb.vert(base), mb.vert(base + along * length)
    r, le = mb.vert(mid + side * width), mb.vert(mid - side * width)
    mb.face((b, r, t), color)
    mb.face((b, t, le), kl.scale_color(color, 0.8))


def _pinnate(mb, pts, side, width, hang, color, sweep=0.3):
    """Hoja pinnada: un folíolo triangular por lado y segmento del raquis, con
    el borde en diente de sierra. 4 triángulos por segmento de dos folíolos."""
    n = len(pts) - 1
    rachis = [mb.vert(p) for p in pts]
    tips = []
    for i in range(n):
        t = (i + 0.5) / n
        along = (pts[i + 1] - pts[i]).normalized()
        w = width * math.sin(math.pi * (0.18 + 0.72 * t)) ** 0.7
        root = pts[i].lerp(pts[i + 1], 0.6) + along * (sweep * (1.0 + 1.6 * t * t) * w)
        tips = [root + side * (s * w) - UP * (hang * w) for s in (1.0, -1.0)]
        tint = kl.scale_color(color, 0.92 + 0.16 * t)
        a, b = rachis[i], rachis[i + 1]
        mb.face((a, mb.vert(tips[0]), b), tint)
        mb.face((a, b, mb.vert(tips[1])), kl.scale_color(tint, 0.8))
    mid = pts[(n + 1) // 2]
    drop = side * (0.9 * width), UP * (hang * width)
    mb.parts.append({"kind": "frond", "radii": [], "path": [
        pts[0].copy(), mid + drop[0] - drop[1], mid - drop[0] - drop[1],
        (tips[0] + tips[1]) * 0.5]})


def _lamina(mb, pts, side, widths, fold, color, torn=0.0):
    """Hoja entera a lo largo de `pts` con semianchos `widths` en los puntos
    interiores. Con `torn` cada tramo lateral es una tira suelta y entre
    tiras queda un desgarro en cuña, como en la hoja de platanera vieja."""
    widths = [0.0] + list(widths) + [0.0]
    center = [mb.vert(p) for p in pts]
    last = len(pts) - 1

    def edge(i, s, toward):
        along = (pts[min(i + 1, last)] - pts[max(i - 1, 0)]).normalized()
        p = pts[i] + side * (s * widths[i]) + side.cross(along) * (fold * widths[i])
        return p.lerp(pts[toward] + (p - pts[i]), torn) if torn else p

    for s, shade in ((1.0, 1.0), (-1.0, 0.78)):
        shared = {} if torn else {i: mb.vert(edge(i, s, i)) for i in range(1, last)}
        for i in range(last):
            j = i + 1
            ring = [center[i]]
            if i > 0:
                ring.append(shared[i] if shared else mb.vert(edge(i, s, j)))
            if j < last:
                ring.append(shared[j] if shared else mb.vert(edge(j, s, i)))
            ring.append(center[j])
            tint = kl.scale_color(color, shade * (0.94 + 0.12 * i / last))
            mb.face(tuple(ring if s > 0 else reversed(ring)), tint)


def _spike(mb, base, tip, radius, color, sides=3):
    """Cono abierto de pocas caras: espigas, brotes y puntas."""
    axis = (tip - base).normalized()
    ring = [mb.vert(p) for p in k2._ring(base, axis, radius, sides, 0.4)]
    apex = mb.vert(tip)
    for k in range(sides):
        mb.face((ring[k], ring[(k + 1) % sides], apex), kl.scale_color(color, 1.0 - 0.1 * (k % 2)))


def _stalk(mb, path, radii, color, lod):
    """Pecíolo: tubo de tres caras, o una cinta de dos triángulos en el LOD1."""
    if lod == 0:
        kl.tube(mb, path, radii, 3, _plain(color))
        return
    a, b = path[0], path[-1]
    side = _side_of((b - a).normalized())
    pts = (a - side * radii[0], a + side * radii[0], b + side * radii[-1], b - side * radii[-1])
    mb.face(tuple(mb.vert(p) for p in pts), color)


def _plain(color):
    return lambda i, k: color


def _start(species, variant, rng, **kwargs):
    """Malla vacía con su altura objetivo y el desfase de ruido."""
    h = kl.variant_height(species, variant, rng, **kwargs)
    mb = kl.MeshBuilder()
    mb.target_height = h
    return mb, h, _offset(rng)


# --------------------------------------------------------------------------
# Lianas y epífitas (acompañante de un árbol de dosel)
# --------------------------------------------------------------------------

# Composición por variante: lianas colgantes, guirnaldas y altura mínima de la
# guirnalda (fracción de la altura del árbol).
LIANA_MIX = [{"hang": 6, "loops": 1, "sag": (0.30, 0.40), "chains": 9, "leaves": 56},
             {"hang": 3, "loops": 4, "sag": (0.07, 0.34), "chains": 6, "leaves": 36},
             {"hang": 5, "loops": 2, "sag": (0.16, 0.26), "chains": 8, "leaves": 32}]


def _host_radius(z, tree):
    """Radio del fuste del árbol anfitrión, con el ensanche de la base."""
    flare = 1.0 + 0.9 * max(0.0, 1.0 - z / (0.066 * tree))
    return tree * kl.lerp(0.022, 0.015, kl.clamp01(z / (0.55 * tree))) * flare


def _liana_plan(rng, variant):
    mix = LIANA_MIX[variant]
    phase = rng.uniform(0, math.tau)
    hang = [{"az": phase + i * math.tau / mix["hang"] + rng.uniform(-0.35, 0.35),
             "top": 0.8 if i == 0 else rng.uniform(0.71, 0.78), "d0": rng.uniform(0.07, 0.19),
             "d1": rng.uniform(0.05, 0.24), "turn": rng.uniform(-0.7, 0.7),
             "r": rng.uniform(0.0017, 0.0029), "bow": rng.uniform(-0.05, 0.08)}
            for i in range(mix["hang"])]
    loops = []
    for i in range(mix["loops"]):
        a = phase + 0.5 + i * math.tau / mix["loops"] + rng.uniform(-0.2, 0.2)
        loops.append({"a": a, "b": a + rng.uniform(1.3, 1.9), "da": rng.uniform(0.17, 0.25),
                      "db": rng.uniform(0.13, 0.22), "za": rng.uniform(0.70, 0.78),
                      "zb": rng.uniform(0.69, 0.77), "r": rng.uniform(0.0024, 0.004),
                      "low": kl.lerp(*mix["sag"], i / max(mix["loops"] - 1, 1))})
    leaves = [{"az": rng.uniform(0, math.tau), "fall": rng.uniform(0.3, 1.2),
               "size": rng.uniform(0.021, 0.032), "t": rng.random(), "tone": rng.uniform(0.8, 1.25)}
              for _ in range(mix["leaves"])]
    chains = [{"az": phase + i * GOLDEN, "d": rng.uniform(0.08, 0.26), "z": rng.uniform(0.66, 0.76),
               "n": 3 + i % 3, "size": rng.uniform(0.032, 0.046)}
              for i in range(mix["chains"])]
    epiphytes = [{"az": phase + 1.0 + i * GOLDEN, "z": 0.09 + 0.075 * i + rng.uniform(-0.015, 0.015),
                  "size": rng.uniform(0.026, 0.036), "spin": rng.uniform(0, math.tau),
                  "spike": i % 2 == 0} for i in range(3 + variant)]
    ferns = [{"az": phase + 3.6 + i * 2.2, "z": 0.16 + 0.17 * i + rng.uniform(-0.02, 0.02),
              "size": rng.uniform(0.05, 0.065)} for i in range(1 + (variant > 0))]
    return {"hang": hang, "loops": loops, "leaves": leaves, "chains": chains,
            "epiphytes": epiphytes, "ferns": ferns, "phase": phase,
            "turns": rng.choice((-1, 1)) * rng.uniform(1.6, 2.2)}


# Muestreo de las lianas colgantes: más denso en el pie, que se ve de cerca.
HANG_STEPS = ((0.0, 0.2, 0.42, 0.64, 0.84, 0.965, 1.0), (0.0, 0.42, 0.84, 1.0))


def _hang_point(p, t, tree, off):
    """Punto de una liana colgante: cae de la copa al suelo con un arqueo
    lateral y un serpenteo que se anula en los extremos; el pie se tiende un
    trecho sobre el suelo."""
    az = p["az"] + p["turn"] * t * t
    dist = kl.lerp(p["d0"], p["d1"], t) + p["bow"] * math.sin(math.pi * t)
    dist += 0.05 * max(0.0, (t - 0.84) / 0.16) ** 2
    q = _polar(az, dist * tree, p["top"] * tree * (1.0 - t))
    wave = math.sin(math.pi * t) * 0.045 * tree
    return q + Vector((kl.fbm(off + UP * (3.1 * t), 1), kl.fbm(off - UP * (3.7 * t), 1), 0.0)) * wave


def _loop_point(p, t, tree):
    """Guirnalda en U entre dos puntos de la copa (parábola ≈ catenaria)."""
    a = _polar(p["a"], p["da"] * tree, p["za"] * tree)
    b = _polar(p["b"], p["db"] * tree, p["zb"] * tree)
    q = a.lerp(b, t)
    depth = 0.5 * (p["za"] + p["zb"]) - p["low"]
    q.z -= depth * tree * (1.0 - abs(2.0 * t - 1.0) ** 2.4)
    return q


def _helix_point(plan, t, tree):
    z = 0.7 * tree * t
    return _polar(plan["phase"] + plan["turns"] * math.tau * t,
                  _host_radius(z, tree) + 0.003 * tree, z)


def _liana_strands(mb, plan, tree, off, lod, wood):
    """Tubos de las lianas. Devuelve la curva de cada una para las hojas."""
    curves = []
    for i, p in enumerate(plan["hang"]):
        curves.append(lambda t, p=p, i=i: _hang_point(p, t, tree, off + UP * (7.0 * i)))
    for p in plan["loops"]:
        curves.append(lambda t, p=p: _loop_point(p, t, tree))
    radii = [p["r"] for p in plan["hang"] + plan["loops"]]
    n_hang = len(plan["hang"])
    for i, (curve, r) in enumerate(zip(curves, radii)):
        loop_steps = 8 if lod == 0 else 4
        ts = HANG_STEPS[lod] if i < n_hang else [k / loop_steps for k in range(loop_steps + 1)]
        tint = kl.scale_color(wood, 0.85 + 0.1 * (i % 4))
        thick = [r * tree * (0.8 + 0.3 * t if i < n_hang else 1.0) for t in ts]
        kl.tube(mb, [curve(t) for t in ts], thick, 3, lambda s, k, c=tint: kl.scale_color(c, 1.0 - 0.13 * k))
    steps = 13 if lod == 0 else 6
    path = [_helix_point(plan, k / steps, tree) for k in range(steps + 1)]
    kl.tube(mb, path, [0.0045 * tree * (1.0 - 0.5 * k / steps) for k in range(steps + 1)], 3,
            lambda s, k: kl.scale_color(wood, 1.1 - 0.13 * k))
    return curves


def _liana_leaves(mb, plan, curves, tree, lod, color):
    """Hojas de trepadora: agrupadas arriba en unas lianas, y en la parte baja
    de la hélice del tronco, que es la que queda a la altura de los ojos."""
    leafy = curves[::2]
    stride, grow = (1, 1.0) if lod == 0 else (5, 1.8)
    n_hang = len(plan["hang"])
    for i, q in list(enumerate(plan["leaves"]))[::stride]:
        if i % 5 < 2:
            t = 0.05 + 0.5 * q["t"] ** 1.4
            base = _helix_point(plan, t, tree)
            out = math.atan2(base.y, base.x) + 0.6 * math.sin(q["az"])
        else:
            c = i % len(leafy)
            t = q["t"] * (0.55 if 2 * c < n_hang else 1.0)
            base, out = leafy[c](0.03 + 0.94 * t), q["az"]
        along = (_dir(out) - UP * q["fall"]).normalized()
        size = q["size"] * grow * tree
        _leaf(mb, base, along, size, 0.42 * size, kl.scale_color(color, q["tone"]), widest=0.32)


def _leaf_chain(mb, c, tree, lod, color):
    """Ramal corto que cuelga de la copa: hojas encadenadas punta con base."""
    count, size = c["n"], c["size"] * tree
    if lod == 1:
        count, size = 2, size * (0.72 * c["n"] + 0.28) / 1.72
    p = _polar(c["az"], c["d"] * tree, c["z"] * tree)
    top = p.copy()
    for k in range(count):
        az = c["az"] + (1.1 if k % 2 else -1.1)
        along = (_dir(az) * 0.32 - UP).normalized()
        _leaf(mb, p, along, size, 0.36 * size, kl.scale_color(color, 0.85 + 0.13 * (k % 3)))
        p = p + along * (0.72 * size)
    mb.parts.append({"kind": "chain", "radii": [0.4 * size], "path": [top, p.copy()]})


def _bromeliad(mb, e, tree, lod, color):
    """Roseta pegada al tronco: hojas en tira que se abren en copa."""
    d = _dir(e["az"])
    base = d * (0.9 * _host_radius(e["z"] * tree, tree)) + UP * (e["z"] * tree)
    axis = (d * 0.75 + UP * 0.65).normalized()
    u, w = _right(e["az"]), _right(e["az"]).cross(axis)
    count, size = (7, e["size"] * tree) if lod == 0 else (3, 1.15 * e["size"] * tree)
    for k in range(count):
        a = e["spin"] + math.tau * k / count
        spread = 0.95 if k % 2 == 0 else 0.6
        along = (axis + (u * math.cos(a) + w * math.sin(a)) * spread).normalized()
        _leaf(mb, base, along, size, (0.15 if lod == 0 else 0.24) * size,
              kl.scale_color(color, 0.9 + 0.1 * (k % 3)), fold=0.5, widest=0.45)
    if e["spike"]:
        _spike(mb, base + axis * (0.3 * size), base + (axis + UP * 0.35) * (1.0 * size),
               0.1 * size, BROMELIAD_SPIKE)


def liana(rng, species, variant, lod):
    """Lianas y epífitas de un árbol de dosel que dibuja otra malla en la misma
    posición: lianas de la copa al suelo, guirnaldas, una trepadora enroscada
    al fuste, ramales de hojas, bromelias y helechos sobre el tronco."""
    mb, h, off = _start(species, variant, rng)
    tree = h / 0.8
    plan = _liana_plan(rng, variant)
    leaf = LIANA_LEAVES[variant]
    curves = _liana_strands(mb, plan, tree, off, lod, LIANA_WOOD[variant])
    _liana_leaves(mb, plan, curves, tree, lod, leaf)
    for c in plan["chains"]:
        _leaf_chain(mb, c, tree, lod, leaf)
    for i, e in enumerate(plan["epiphytes"]):
        _bromeliad(mb, e, tree, lod, BROMELIAD[i % 2])
    for f in plan["ferns"]:
        root = _polar(f["az"], 0.9 * _host_radius(f["z"] * tree, tree), f["z"] * tree)
        for k in range(5 if lod == 0 else 2):
            az = f["az"] + (k - (2 if lod == 0 else 0.5)) * (0.62 if lod == 0 else 1.5)
            pts = _arc(root, az, 0.75 - 0.2 * (k % 2), f["size"] * tree, 1.7, 2 if lod == 0 else 1)
            _pinnate(mb, pts, _right(az), 0.27 * f["size"] * tree, 0.3, EPIPHYTE_FERN)
    mb.clamp_ground()
    mb.tone(0, 0.10, 0.8, off)
    return mb


# --------------------------------------------------------------------------
# Matapalo
# --------------------------------------------------------------------------

# k: raíces por sentido de giro; skirt: radio de apoyo; waist: radio de la
# celosía; crown: grupos de copa (acimut relativo, distancia, z, radio, alto).
STRANGLER_FORMS = [
    {"k": 5, "skirt": 0.085, "waist": 0.034, "bole": 0.50, "pillars": 1,
     "crown": [(0.0, 0.0, 0.84, 0.20, 0.16), (0.4, 0.17, 0.73, 0.17, 0.12), (1.9, 0.18, 0.77, 0.16, 0.12),
               (3.3, 0.16, 0.70, 0.18, 0.12), (4.9, 0.18, 0.75, 0.16, 0.12)]},
    {"k": 5, "skirt": 0.12, "waist": 0.042, "bole": 0.42, "pillars": 3,
     "crown": [(0.0, 0.05, 0.85, 0.24, 0.15), (0.2, 0.30, 0.70, 0.19, 0.11), (1.7, 0.22, 0.76, 0.19, 0.11),
               (3.0, 0.27, 0.64, 0.17, 0.10), (4.6, 0.24, 0.73, 0.20, 0.11)]},
    {"k": 4, "skirt": 0.10, "waist": 0.036, "bole": 0.46, "pillars": 2,
     "crown": [(0.6, 0.10, 0.89, 0.17, 0.11), (3.9, 0.16, 0.80, 0.18, 0.11), (0.2, 0.25, 0.68, 0.18, 0.10),
               (2.2, 0.20, 0.61, 0.19, 0.10), (5.1, 0.22, 0.66, 0.16, 0.09)]},
]
STRANGLER_LEVELS = (0.0, 0.07, 0.19, 0.35, 0.54, 0.76, 1.0)


def _strangler_nodes(rng, form):
    """Nudos de la celosía: en cada nivel las raíces de un sentido se funden
    con las del otro en el mismo punto (acimut, radio y altura con azar)."""
    k = form["k"]
    nodes = {}
    for lev, z in enumerate(STRANGLER_LEVELS):
        for slot in range(2 * k):
            swell = 1.0 + 1.1 * max(0.0, 1.0 - z / 0.2) ** 2
            swell *= 0.4 if z == 1.0 else 1.0  # se cierran en la horquilla
            nodes[lev, slot] = (math.pi * slot / k + rng.uniform(-0.17, 0.17),
                                form["waist"] * swell * rng.uniform(0.85, 1.15),
                                form["bole"] * (z + rng.uniform(-0.025, 0.025) * (0 < z < 1)))
    feet = [{"az": rng.uniform(-0.1, 0.1), "reach": form["skirt"] * rng.uniform(0.75, 1.25),
             "r": rng.uniform(0.0065, 0.0125)} for _ in range(2 * k)]
    filled = [(lev, slot) for lev in range(1, 5) for slot in range(2 * k)
              if (lev + slot) % 2 == 0 and rng.random() < 0.3]
    return nodes, feet, filled


def _strangler_lattice(mb, form, nodes, feet, filled, h, lod):
    k = form["k"]
    levels = range(7) if lod == 0 else (0, 1, 3, 6)
    for i in range(2 * k):
        sense = 1 if i < k else -1
        foot = feet[i]
        path = []
        for lev in levels:
            az, dist, z = nodes[lev, (2 * i + sense * lev) % (2 * k)]
            if lev == 0:
                az = 2.0 * math.pi * i / k + sense * 0.3 * math.pi / k + foot["az"]
                dist, z = foot["reach"], 0.0
            path.append(_polar(az, dist * h, z * h))
        radii = [foot["r"] * h * (0.45 if lev == 0 else 1.25 - 0.65 * STRANGLER_LEVELS[lev]) for lev in levels]
        tint = kl.scale_color(STRANGLER_ROOT, 0.86 + 0.09 * (i % 4))
        kl.tube(mb, path, radii, 3, lambda s, q, c=tint: kl.scale_color(c, 1.0 - 0.1 * q),
                phase=0.5 * i)
    if lod == 0:
        for lev, slot in filled:
            ring = [(lev, slot), (lev + 1, (slot + 1) % (2 * k)), (lev + 2, slot),
                    (lev + 1, (slot - 1) % (2 * k))]
            pts = [_polar(nodes[n][0], 0.96 * nodes[n][1] * h, nodes[n][2] * h) for n in ring]
            idx = [mb.vert(p) for p in pts]
            mb.face((idx[0], idx[1], idx[2]), kl.scale_color(STRANGLER_ROOT, 0.66))
            mb.face((idx[0], idx[2], idx[3]), kl.scale_color(STRANGLER_ROOT, 0.58))


def strangler(rng, species, variant, lod):
    """Matapalo: el fuste es una celosía hueca de raíces fundidas en nudos que
    se abre en faldón al llegar al suelo; copa ancha de cúpulas desiguales y
    raíces aéreas que cuelgan de las ramas, algunas ya hechas pilar."""
    form = STRANGLER_FORMS[variant]
    mb, h, off = _start(species, variant, rng)
    phase = rng.uniform(0, math.tau)
    nodes, feet, filled = _strangler_nodes(rng, form)
    aerial = [{"t": rng.uniform(0.55, 0.95), "drop": rng.uniform(0.35, 0.75),
               "sway": rng.uniform(-0.02, 0.02), "limb": i % 4} for i in range(6)]

    _strangler_lattice(mb, form, nodes, feet, filled, h, lod)
    fork = UP * (form["bole"] * h * 0.97)
    lumps = [(phase + a, d * h, z * h, r * h, t * h) for a, d, z, r, t in form["crown"]]
    limbs = []
    for a, d, z, r, t in lumps[1:]:
        end = _polar(a, d, z - 0.3 * t)
        knee = fork.lerp(end, 0.55) - UP * (0.015 * h)
        limbs.append((fork, knee, end))
        path = [fork, knee, end] if lod == 0 else [fork, end]
        kl.tube(mb, path, [0.013 * h, 0.009 * h, 0.005 * h] if lod == 0 else [0.013 * h, 0.005 * h],
                3, _plain(STRANGLER_ROOT))
    for i, q in enumerate(aerial):
        _, knee, end = limbs[q["limb"]]
        p = knee.lerp(end, q["t"])
        pillar = i < form["pillars"]
        foot = Vector((p.x * (1 + q["sway"]), p.y, 0.0 if pillar else p.z * (1.0 - q["drop"])))
        r = 0.0045 * h if pillar else 0.0022 * h
        path = [p, foot]
        if lod == 0 and pillar:
            path.insert(1, p.lerp(foot, 0.6) + _dir(1.7 * i) * (0.018 * h))
        kl.tube(mb, path, [r, 1.2 * r, 1.7 * r][:len(path)] if pillar else [r, 0.5 * r], 3,
                _plain(kl.scale_color(STRANGLER_ROOT, 0.8)))
    mb.tone(0, 0.12, 0.5, off)

    first = len(mb.faces)
    shape = ("ico", 1) if lod == 0 else ("ring", 6, 3)
    for i, (a, d, z, r, t) in enumerate(lumps):
        kl.blob(mb, _polar(a, d, z), (r, 0.92 * r, t), STRANGLER_LEAVES[variant],
                off + Vector((5.3 * i, 0, 0)), shape, lump=0.3, flat_bottom=0.45)
    mb.shade_vertical(first, 0.5 * h, h, dark=0.7, light=1.18, under=0.66)
    mb.tone(first, 0.10, 0.4, off)
    return mb


# --------------------------------------------------------------------------
# Palmeras y helecho arborescente
# --------------------------------------------------------------------------

def _acai_stem(mb, s, h, lod, color):
    """Un estípite con su capitel, hojas lacias y racimos."""
    top = _polar(s["az"], s["lean"] * h, s["z"] * h)
    base = _polar(s["az"], 0.014 * h, 0.0)
    ctrl = [base, base + UP * (0.35 * s["z"] * h), top - UP * (0.3 * s["z"] * h), top]
    steps = 5 if lod == 0 else 2
    r = 0.0065 * h
    kl.tube(mb, kl.bezier_path(*ctrl, steps), [r * (1.5 if i == 0 else 1.0) for i in range(steps + 1)],
            4 if lod == 0 else 3,
            lambda i, k: kl.scale_color(ACAI_STEM, (1.0 if i % 2 else 0.86) - 0.05 * (k % 2)))
    neck = top + UP * (0.075 * h)
    if lod == 0:
        kl.tube(mb, [top, top + UP * (0.028 * h), neck], [1.3 * r, 1.75 * r, 0.9 * r], 4,
                lambda i, k: ACAI_SHAFT_LOW if i == 0 else ACAI_SHAFT)
    else:
        kl.tube(mb, [top, neck], [1.6 * r, 0.9 * r], 3, _plain(ACAI_SHAFT))
    for f in s["fronds"]:
        pts = _arc(neck, f["az"], f["elev"], f["len"] * h, f["droop"], 4 if lod == 0 else 2)
        _pinnate(mb, pts, _right(f["az"]), 0.052 * h, 1.0, color, sweep=0.5)
    mb.parts.append({"kind": "crown", "radii": [], "path": [neck.copy()]})
    for a in s["bunches"][:2 if lod == 0 else 1]:
        _spike(mb, top + _dir(a) * (2.6 * r) - UP * (0.055 * h), top + _dir(a) * r + UP * (0.004 * h),
               0.013 * h, ACAI_FRUIT, 4 if lod == 0 else 3)


def acai(rng, species, variant, lod):
    """Açaí: macolla de estípites muy finos que divergen de una base común,
    cada uno con su corona de hojas pinnadas de folíolos colgantes."""
    mb, h, off = _start(species, variant, rng)
    count = (3, 5, 4)[variant]
    phase = rng.uniform(0, math.tau)
    stems = []
    for i in range(count):
        n = (9, 6, 7)[variant]
        spin = rng.uniform(0, math.tau)
        stems.append({
            "az": phase + math.tau * i / count + rng.uniform(-0.3, 0.3),
            "lean": rng.uniform(0.10, 0.19) * (0.6 if i == 0 else 1.0),
            "z": 0.80 if i == 0 else rng.uniform(0.46, 0.74),
            "bunches": [rng.uniform(0, math.tau) for _ in range(2)],
            "fronds": [{"az": spin + GOLDEN * k, "elev": math.radians(74 - 62 * k / (n - 1)),
                        "len": rng.uniform(0.19, 0.235), "droop": rng.uniform(1.15, 1.6)}
                       for k in range(n)]})
    for s in stems:
        _acai_stem(mb, s, h, lod, ACAI_FROND[variant])
    mb.tone(0, 0.08, 0.9, off)
    return mb


WALKING_FORMS = [{"roots": 9, "spread": 0.050, "lean": 0.02, "fronds": 7},
                 {"roots": 12, "spread": 0.080, "lean": 0.13, "fronds": 8},
                 {"roots": 11, "spread": 0.062, "lean": 0.07, "fronds": 7}]


def _wedge_frond(mb, pts, side, width, color, pairs):
    """Hoja de Socratea: segmentos en cuña, estrechos en el raquis y truncados
    y dentados en la punta, con un segmento terminal en abanico."""
    n = len(pts) - 1

    def at(t):
        i = min(int(t * n), n - 1)
        return pts[i].lerp(pts[i + 1], t * n - i)

    half = _side_of(pts[-1] - pts[0]) * (0.05 * width)
    edges = [(mb.vert(p - half), mb.vert(p + half)) for p in pts]
    for (l0, r0), (l1, r1) in zip(edges, edges[1:]):
        mb.face((l0, r0, r1, l1), WALKING_SHAFT)
    for k in range(pairs + 1):
        t = 0.2 + 0.72 * k / pairs
        a, b = at(t - 0.03), at(min(t + 0.03, 1.0))
        along = (b - a).normalized()
        w = width * math.sin(math.pi * (0.28 + 0.5 * k / pairs)) ** 0.6
        for s in (1.0, -1.0):
            out = (side * s + along * (0.35 + 1.3 * (k == pairs))).normalized()
            across = (along - out * along.dot(out)).normalized()
            end = a + out * w - UP * (0.35 * w)
            gap = 0.42 * w
            ids = [mb.vert(p) for p in (a, end - across * gap, end + out * (0.18 * w), end + across * gap, b)]
            tint = kl.scale_color(color, (1.0 if s > 0 else 0.78) * (0.92 + 0.05 * (k % 3)))
            for tri in ((0, 1, 2), (0, 2, 4), (4, 2, 3)):
                f = tuple(ids[q] for q in tri)
                mb.face(f if s > 0 else tuple(reversed(f)), tint)
    mid = at(0.55)
    drop = UP * (0.35 * width)
    mb.parts.append({"kind": "frond", "radii": [], "path": [
        pts[0].copy(), mid + side * width - drop, mid - side * width - drop, pts[-1].copy()]})


def _stilt_roots(mb, roots, stem_at, h, r, lod):
    """Cono de raíces zancudas: rectas y tiesas, con la punta más clara."""
    for i, q in enumerate(roots):
        z = q["z"] * h
        start = stem_at(z) + _dir(q["az"]) * (0.5 * r)
        foot = _polar(q["az"], q["reach"] * h, 0.0)
        knee = start.lerp(foot, 0.45) + _dir(q["az"]) * (0.10 * q["reach"] * h) + UP * (0.10 * z)
        path = [start, knee, foot] if lod == 0 else [start, foot]
        tint = kl.scale_color(WALKING_ROOT, 0.85 + 0.1 * (i % 4))
        kl.tube(mb, path, [0.55 * r, 0.5 * r, 0.42 * r][:len(path)], 3,
                lambda s, k, c=tint: kl.mix_color(c, WALKING_ROOT_TIP, 0.45 * s))


def walking_palm(rng, species, variant, lod):
    """Palmera caminante (Socratea): un cono de raíces zancudas levanta el
    estípite del suelo; pocas hojas, de segmentos anchos en cuña."""
    form = WALKING_FORMS[variant]
    mb, h, off = _start(species, variant, rng)
    phase = rng.uniform(0, math.tau)
    cone = 0.14
    roots = [{"az": phase + i * GOLDEN + rng.uniform(-0.2, 0.2), "z": cone * rng.uniform(0.62, 1.0),
              "reach": form["spread"] * rng.uniform(0.75, 1.15)} for i in range(form["roots"])]
    fronds = [{"az": phase + i * GOLDEN, "elev": math.radians(68 - 66 * i / (form["fronds"] - 1)),
               "len": rng.uniform(0.21, 0.26), "droop": rng.uniform(0.75, 1.05)}
              for i in range(form["fronds"])]
    r = 0.0085 * h
    lean = _dir(phase) * (form["lean"] * h)
    foot, top = UP * (0.55 * cone * h), lean + UP * (0.78 * h)
    ctrl = [foot, UP * (0.3 * h) + lean * 0.05, UP * (0.55 * h) + lean * 0.7, top]

    def stem_at(z):
        return kl.bezier_path(*ctrl, 20)[min(int(20 * max(z - foot.z, 0.0) / (top.z - foot.z)), 20)]

    steps = 6 if lod == 0 else 3
    radii = [r * (0.7 if i == 0 else 1.05 - 0.2 * i / steps) for i in range(steps + 1)]
    kl.tube(mb, kl.bezier_path(*ctrl, steps), radii, 5 if lod == 0 else 4,
            lambda i, k: kl.scale_color(WALKING_STEM, 1.0 if i % 2 else 0.84))
    _stilt_roots(mb, roots, stem_at, h, r, lod)
    neck = top + UP * (0.09 * h)
    path = [top, top + UP * (0.03 * h), neck] if lod == 0 else [top, neck]
    kl.tube(mb, path, [1.1 * r, 1.6 * r, 0.8 * r] if lod == 0 else [1.5 * r, 0.8 * r],
            5 if lod == 0 else 3, _plain(WALKING_SHAFT))
    for f in fronds:
        pts = _arc(neck, f["az"], f["elev"], f["len"] * h, f["droop"], 4)
        if lod == 0:
            _wedge_frond(mb, pts, _right(f["az"]), 0.066 * h, WALKING_LEAF[variant], 4)
        else:
            _pinnate(mb, pts, _right(f["az"]), 0.075 * h, 0.35, WALKING_LEAF[variant])
    mb.clamp_ground()
    mb.tone(0, 0.09, 0.8, off)
    return mb


def _crozier(mb, base, c, size, lod):
    """Báculo: fronde joven que sube y se enrolla en espiral hacia fuera."""
    d = _dir(c["az"])
    neck = base + d * (0.16 * size) + UP * (c["rise"] * size)
    path = [base, neck]
    turns = 6 if lod == 0 else 2
    for k in range(1, turns + 1):
        a = math.pi - 1.45 * math.pi * k / turns
        rad = 0.17 * size * (1.0 - 0.55 * k / turns)
        hub = neck + d * (0.17 * size)
        path.append(hub + d * (rad * math.cos(a)) + UP * (rad * math.sin(a)))
    radii = [0.05 * size * (1.0 - 0.45 * k / (len(path) - 1)) for k in range(len(path))]
    kl.tube(mb, path, radii, 3, lambda i, k: kl.scale_color(TREEFERN_CROZIER, 1.0 - 0.12 * k))


def treefern(rng, species, variant, lod):
    """Helecho arborescente: estípite oscuro y fibroso más grueso abajo,
    corona ancha y casi plana de frondes largas, faldón de frondes secas y
    báculos enrollados en el centro."""
    mb, h, off = _start(species, variant, rng)
    phase = rng.uniform(0, math.tau)
    count = (10, 12, 11)[variant]
    length = 1.25 + (0.26, 0.20, 0.17)[variant] * h
    lean = _dir(phase) * ((0.03, 0.16, 0.07)[variant] * h)
    fronds = [{"az": phase + i * math.tau / count + rng.uniform(-0.12, 0.12),
               "elev": math.radians((46.0, 34.0, 24.0)[i % 3] + rng.uniform(-5, 5)),
               "len": length * rng.uniform(0.88, 1.08), "droop": rng.uniform(0.95, 1.25)}
              for i in range(count)]
    dead = [{"az": phase + 0.4 + i * GOLDEN, "len": length * rng.uniform(0.4, 0.55)}
            for i in range((3, 4, 5)[variant])]
    curls = [{"az": phase + 1.0 + i * math.tau / 3, "rise": rng.uniform(0.55, 0.95)} for i in range(3)]

    top = lean + UP * (h - 0.36 * length)
    ctrl = [Vector((0, 0, 0)), UP * (0.35 * top.z), lean * 0.75 + UP * (0.65 * top.z), top]
    steps = 5 if lod == 0 else 2
    r = 0.055 + 0.011 * h
    radii = [r * kl.lerp(2.1, 1.0, min(2.2 * i / steps, 1.0)) for i in range(steps + 1)]
    kl.tube(mb, kl.bezier_path(*ctrl, steps), radii, 7 if lod == 0 else 4,
            lambda i, k: kl.scale_color(TREEFERN_STEM, 1.0 + 0.45 * ((i + 2 * k) % 3 == 0)),
            radial_fn=(lambda i, k: 1.15 if (i + k) % 2 else 0.85) if lod == 0 else None)
    for f in dead:
        pts = _arc(top, f["az"], -0.45, f["len"], 1.5, 3 if lod == 0 else 1)
        _pinnate(mb, pts, _right(f["az"]), 0.065 * length, 0.7, TREEFERN_DEAD)
    mb.parts = [p for p in mb.parts if p["kind"] != "frond"]
    for i, f in enumerate(fronds):
        pts = _arc(top, f["az"], f["elev"], f["len"], f["droop"], 7 if lod == 0 else 3)
        _pinnate(mb, pts, _right(f["az"]), (0.17 if lod == 0 else 0.19) * length, 0.28,
                 kl.scale_color(TREEFERN_FROND[variant], 0.92 + 0.08 * (i % 3)))
    for c in curls:
        _crozier(mb, top, c, 0.36 * length, lod)
    mb.tone(0, 0.08, 1.4, off)
    return mb


# --------------------------------------------------------------------------
# Matas de hoja ancha
# --------------------------------------------------------------------------

HELICONIA_FORMS = [{"leaves": 8, "spikes": 3, "hanging": True, "torn": (3,), "lean": (0.10, 0.30)},
                   {"leaves": 9, "spikes": 4, "hanging": False, "torn": (2, 5), "lean": (0.16, 0.46)},
                   {"leaves": 9, "spikes": 3, "hanging": True, "torn": (1, 4, 7), "lean": (0.06, 0.24)}]


def _bract(mb, root, out, size, color):
    """Bráctea en barquilla: quilla abajo y dos bordes que se abren."""
    side = _side_of(out)
    keel, tip = mb.vert(root - UP * (0.22 * size)), mb.vert(root + out * size + UP * (0.18 * size))
    mb.face((keel, tip, mb.vert(root + side * (0.17 * size) + UP * (0.2 * size))), color)
    mb.face((keel, mb.vert(root - side * (0.17 * size) + UP * (0.2 * size)), tip),
            kl.scale_color(color, 0.8))


def _inflorescence(mb, q, h, lod, hanging, color):
    """Inflorescencia de brácteas alternas en zigzag, erguida o colgante."""
    d, side = _dir(q["az"]), _right(q["az"])
    base = _polar(q["az"], 0.03 * h, 0.0)
    if hanging:
        crook = base + d * (0.24 * h) + UP * (q["z"] * h)
        end = crook + d * (0.09 * h) - UP * (0.42 * h)
        path = [base, base + d * (0.09 * h) + UP * (0.72 * q["z"] * h), crook,
                crook + d * (0.07 * h) - UP * (0.07 * h), end]
        a, b = path[3], end
        path = path if lod == 0 else [base, crook, end]
    else:
        end = base + d * (0.20 * h) + UP * (q["z"] * h)
        a, b = base.lerp(end, 0.55), end
        path = [base, end]
    kl.tube(mb, path, [0.008 * h] * len(path), 3, _plain(kl.mix_color(HELICONIA_STALK, color, 0.25)))
    count = 7 if lod == 0 else 3
    for k in range(count):
        t = k / (count - 1)
        s = 1.0 if k % 2 else -1.0
        out = (side * s + (UP * -0.25 if hanging else UP * 0.55) + d * 0.2).normalized()
        size = (0.125 if lod == 0 else 0.16) * h * (1.0 - 0.45 * t)
        _bract(mb, a.lerp(b, t), out, size, kl.mix_color(color, (0.90, 0.55, 0.05), 0.35 * (k % 2)))


def heliconia(rng, species, variant, lod):
    """Heliconia: mata de hojas de platanera erguidas desde el suelo sobre
    pecíolos largos, alguna rasgada, e inflorescencias rojo-naranja."""
    form = HELICONIA_FORMS[variant]
    mb, h, off = _start(species, variant, rng)
    phase = rng.uniform(0, math.tau)
    leaves = [{"az": phase + i * GOLDEN, "lean": kl.lerp(*form["lean"], i / (form["leaves"] - 1)),
               "tall": 1.0 - 0.45 * i / (form["leaves"] - 1) + rng.uniform(-0.05, 0.05),
               "w": rng.uniform(0.085, 0.115), "droop": rng.uniform(0.5, 0.9)}
              for i in range(form["leaves"])]
    spikes = [{"az": phase + 0.9 + i * math.tau / form["spikes"], "z": rng.uniform(0.62, 0.78)}
              for i in range(form["spikes"])]
    for i, q in enumerate(leaves):
        tall = q["tall"] * h
        base = _polar(q["az"], 0.035 * h, 0.0)
        neck = base + _dir(q["az"]) * (0.7 * q["lean"] * tall) + UP * (0.42 * tall)
        _stalk(mb, [base, neck], [0.014 * h, 0.007 * h], HELICONIA_STALK, lod)
        elev = math.radians(84.0 - 75.0 * q["lean"])
        torn = i in form["torn"]
        n = (5 if torn else 4) if lod == 0 else 2
        pts = _arc(neck, q["az"], elev, 0.66 * tall, q["droop"], n)
        shape = {2: (1.05,), 4: (0.86, 1.0, 0.72), 5: (0.8, 1.0, 0.95, 0.66)}[n]
        _lamina(mb, pts, _right(q["az"]), [w * q["w"] * h for w in shape], 0.35,
                kl.scale_color(HELICONIA_LEAF[variant], 0.88 + 0.12 * (i % 3)),
                torn=0.14 if torn and lod == 0 else 0.0)
    for i, q in enumerate(spikes):
        _inflorescence(mb, q, h, lod, form["hanging"], HELICONIA_BRACT[(variant + i % 2) % 3])
    mb.clamp_ground()
    mb.tone(0, 0.08, 1.3, off)
    return mb


# Contorno de media hoja en coordenadas (a lo largo, ancho): corazón de
# filodendro, costilla de Adán con escotaduras y punta de flecha de taro. El
# índice `split` separa los puntos que cuelgan del seno de los del nervio.
AROID_OUTLINES = [
    {"pts": [(-0.20, 0.50), (0.12, 1.0), (0.55, 0.72)], "split": 1, "aspect": 0.46},
    {"pts": [(-0.17, 0.52), (0.10, 1.0), (0.20, 0.42), (0.38, 1.02), (0.45, 0.38), (0.68, 0.72)],
     "split": 2, "aspect": 0.52},
    {"pts": [(-0.36, 0.62), (0.02, 0.92), (0.48, 0.66)], "split": 1, "aspect": 0.40}]
AROID_FORMS = [{"leaves": 10, "elev": (72, 18), "reach": 0.62, "size": 0.78, "tilt": (0.35, 1.0)},
               {"leaves": 8, "elev": (78, 26), "reach": 0.72, "size": 0.86, "tilt": (0.25, 0.8)},
               {"leaves": 7, "elev": (86, 54), "reach": 0.80, "size": 0.62, "tilt": (0.9, 1.5)}]


def _heart_leaf(mb, root, az, tilt, length, outline, color, lod):
    """Lámina acorazonada unida al pecíolo por el seno, doblada por el nervio
    y con la punta caída. `tilt` es cuánto mira hacia abajo la punta."""
    along = (_dir(az) - UP * tilt).normalized()
    side = _right(az)
    normal = side.cross(along)
    width = outline["aspect"] * length

    def at(x, y, z):
        return root + along * (x * length) + side * (y * width) + normal * (z * length)

    sinus, mid, tip = (mb.vert(at(*p)) for p in ((0, 0, 0), (0.36, 0, 0.0), (1.0, 0, -0.16)))
    pts, split = outline["pts"], outline["split"]
    if lod == 1:
        pts, split = [pts[0], (0.18, 1.0)], 1
    for s, shade in ((1.0, 1.0), (-1.0, 0.76)):
        rim = [mb.vert(at(x, s * y, 0.10 * y - 0.18 * max(x - 0.3, 0.0))) for x, y in pts]
        tris = [(sinus, rim[k], rim[k + 1]) for k in range(split)] + [(sinus, rim[split], mid)]
        tris += [(mid, rim[k], rim[k + 1]) for k in range(split, len(rim) - 1)] + [(mid, rim[-1], tip)]
        for t in tris:
            mb.face(t if s > 0 else tuple(reversed(t)), kl.scale_color(color, shade))
    if lod == 0:
        w = 0.035
        rib = [mb.vert(at(x, y, z)) for x, y, z in ((0.0, w, 0.012), (0.0, -w, 0.012), (0.36, -w, 0.012),
                                                    (0.36, w, 0.012), (0.94, 0, -0.13))]
        mb.face((rib[0], rib[3], rib[2], rib[1]), AROID_RIB)
        mb.face((rib[3], rib[4], rib[2]), AROID_RIB)


def aroid(rng, species, variant, lod):
    """Arácea de suelo: filodendro, costilla de Adán u oreja de elefante según
    la variante. Mata ancha de hojas grandes, cada una en su pecíolo."""
    form = AROID_FORMS[variant]
    mb, h, off = _start(species, variant, rng)
    phase = rng.uniform(0, math.tau)
    n = form["leaves"]
    leaves = [{"az": phase + i * GOLDEN + rng.uniform(-0.15, 0.15), "t": i / (n - 1),
               "size": form["size"] * h * rng.uniform(0.85, 1.1), "stalk": rng.uniform(0.92, 1.05)}
              for i in range(n)]
    for i, q in enumerate(leaves):
        elev = math.radians(kl.lerp(*form["elev"], q["t"]))
        reach = h * kl.lerp(1.0, form["reach"], q["t"]) * q["stalk"]
        base = _polar(q["az"], 0.05 * h, 0.0)
        root = base + _dir(q["az"]) * (math.cos(elev) * reach) + UP * (math.sin(elev) * reach)
        bend = base.lerp(root, 0.5) + UP * (0.06 * h)
        _stalk(mb, [base, bend, root], [0.022 * h, 0.018 * h, 0.012 * h], AROID_STALK, lod)
        _heart_leaf(mb, root, q["az"], kl.lerp(*form["tilt"], 1.0 - q["t"]) if variant == 2
                    else kl.lerp(*form["tilt"], q["t"]), q["size"], AROID_OUTLINES[variant],
                    kl.scale_color(AROID_LEAF[variant], 0.85 + 0.15 * (i % 3)), lod)
    mb.clamp_ground()
    mb.tone(0, 0.10, 2.0, off)
    return mb


# --------------------------------------------------------------------------
# Guadua
# --------------------------------------------------------------------------

BAMBOO_FORMS = [{"thick": 7, "thin": 3, "reach": (0.12, 0.30), "leaves": 10},
                {"thick": 8, "thin": 4, "reach": (0.22, 0.48), "leaves": 7},
                {"thick": 6, "thin": 6, "reach": (0.10, 0.40), "leaves": 9}]
BAMBOO_NODES = (0.075, 0.18)


def _culm_ts(culm, lod):
    """Parámetros de los anillos de la caña: dos por nudo marcado (la banda
    clara) en la parte baja y tres para el arco de arriba."""
    if lod == 1:
        return [0.0, 0.5, 1.0], set()
    if not culm["thick"]:
        return [0.0, 0.4, 0.72, 1.0], set()
    ts, bands = [0.0], set()
    for t in BAMBOO_NODES:
        bands.add(len(ts))
        ts += [t * culm["node"], t * culm["node"] + 0.009]
    return ts + [0.48, 0.74, 1.0], bands


def _culm(mb, c, h, lod, color, leaf):
    """Caña arqueada hacia fuera con sus penachos de hojas lanceoladas."""
    d = _dir(c["az"])
    base = _polar(c["az"], c["root"] * h, 0.0)
    tip = base + d * (c["reach"] * h) + UP * (c["z"] * h)
    ctrl = [base, base + d * (0.04 * h) + UP * (0.5 * c["z"] * h),
            base + d * (0.45 * c["reach"] * h) + UP * (1.02 * c["z"] * h), tip]

    def at(t):
        u = 1.0 - t
        return (ctrl[0] * u ** 3 + ctrl[1] * (3 * u * u * t) + ctrl[2] * (3 * u * t * t) + ctrl[3] * t ** 3)

    ts, bands = _culm_ts(c, lod)
    r = c["r"] * h
    radii = [r * (1.0 - 0.8 * t) * (1.35 if i in bands or i - 1 in bands else 1.0)
             for i, t in enumerate(ts)]
    kl.tube(mb, [at(t) for t in ts], radii, 3,
            lambda i, k: BAMBOO_NODE if i in bands else kl.scale_color(color, 1.05 - 0.14 * k))
    leaves = c["leaves"] if lod == 0 else c["leaves"][::3]
    for q in leaves:
        size = q["size"] * h * (1.0 if lod == 0 else 1.55)
        along = (_dir(q["az"]) * 0.75 + d * 0.35 - UP * q["fall"]).normalized()
        _leaf(mb, at(q["t"]), along, size, 0.15 * size, kl.scale_color(leaf, q["tone"]), widest=0.35)
    mb.parts.append({"kind": "plume", "radii": [0.055 * h], "path": [at(0.45), at(0.8), at(1.0)]})


def bamboo(rng, species, variant, lod):
    """Guadua: macolla de cañas arqueadas hacia fuera, con los nudos claros a
    la altura de los ojos y penachos de hojas en la mitad alta."""
    form = BAMBOO_FORMS[variant]
    mb, h, off = _start(species, variant, rng)
    phase = rng.uniform(0, math.tau)
    total = form["thick"] + form["thin"]
    culms = []
    for i in range(total):
        thick = i < form["thick"]
        culms.append({
            "az": phase + i * GOLDEN + rng.uniform(-0.2, 0.2), "root": rng.uniform(0.015, 0.05),
            "reach": kl.lerp(*form["reach"], rng.random()), "thick": thick,
            "z": (1.0 if i == 0 else rng.uniform(0.72, 0.97)) * (1.0 if thick else 0.72),
            "r": rng.uniform(0.0062, 0.0078) if thick else 0.0036, "node": rng.uniform(0.75, 1.3),
            "leaves": [{"t": 1.0 - 0.56 * (k // 3 * 3 + 0.8 * rng.random()) / form["leaves"],
                        "az": k * GOLDEN + phase, "fall": rng.uniform(0.35, 1.1),
                        "size": rng.uniform(0.075, 0.11), "tone": rng.uniform(0.75, 1.2)}
                       for k in range(form["leaves"])]})
    shoots = [(rng.uniform(0, math.tau), rng.uniform(0.05, 0.075), rng.uniform(0.06, 0.13)) for _ in range(3)]
    for c in culms:
        _culm(mb, c, h, lod, BAMBOO_CULM[variant], BAMBOO_LEAF[variant])
    for az, d, z in shoots:
        _spike(mb, _polar(az, d * h, 0.0), _polar(az, 1.1 * d * h, z * h), 0.009 * h, BAMBOO_SHOOT)
    mb.clamp_ground()
    mb.tone(0, 0.08, 0.9, off)
    return mb


# --------------------------------------------------------------------------
# Tronco caído
# --------------------------------------------------------------------------

LOG_FORMS = [
    {"len": 8.6, "r": 0.34, "taper": 0.72, "roots": 8, "stubs": 1, "fungi": 6, "seedlings": 4, "kind": "whole"},
    {"len": 11.0, "r": 0.50, "taper": 0.66, "roots": 9, "stubs": 1, "fungi": 3, "seedlings": 3, "kind": "snapped"},
    {"len": 13.4, "r": 0.60, "taper": 0.55, "roots": 10, "stubs": 1, "fungi": 6, "seedlings": 2, "kind": "forked"}]
LOG_SNAP = 0.56  # fracción de la longitud donde se partió el tronco "snapped"


def _log_axis(form, bend, t):
    """Eje y radio del tronco tumbado: la generatriz inferior toca z = 0. El
    tronco partido tiene la segunda mitad girada y desplazada."""
    r = form["r"] * kl.lerp(1.0, form["taper"], t)
    if t < 0.12:
        r *= 1.0 + 0.35 * (1.0 - t / 0.12)
    y = bend * math.sin(math.pi * t)
    if form["kind"] == "snapped" and t > LOG_SNAP:
        y += math.copysign(0.3 + 3.2 * (t - LOG_SNAP), bend)
    return Vector((form["len"] * (t - 0.5) * 0.96, y, r)), r


def _broken_end(mb, ring, center, r, sense, lod):
    """Extremo astillado: madera clara hundida y puntas de astilla. `sense`
    es +1 si el corte mira a +X y −1 si mira a −X."""
    n = len(ring)
    heart = mb.vert(center - Vector((sense * 0.5 * r, 0, 0)))
    for k in range(n):
        tri = (ring[k], ring[(k + 1) % n], heart)
        mb.face(tri if sense > 0 else tuple(reversed(tri)), kl.scale_color(LOG_WOOD, 0.75 + 0.15 * (k % 3)))
    for k in range(0, n, 2 if lod == 0 else 3):
        a, b = ring[k], ring[(k + 1) % n]
        point = mb.verts[a].lerp(mb.verts[b], 0.5) + Vector((sense * r * (0.6 + 0.5 * ((k * 7) % 3)), 0, 0))
        tri = (a, mb.vert(point), b)
        mb.face(tri if sense > 0 else tuple(reversed(tri)), LOG_WOOD)


def _log_piece(mb, form, bend, off, lod, t0, t1, steps):
    """Tramo de tronco entre t0 y t1, con musgo en las caras que miran al
    cielo. Devuelve los anillos de los dos extremos."""
    sides = 9 if lod == 0 else 6
    ts = [kl.lerp(t0, t1, i / steps) for i in range(steps + 1)]
    axis = [_log_axis(form, bend, t) for t in ts]

    def color(i, k):
        up = -math.sin(math.tau * (k + 0.5) / sides)
        patch = 0.45 * kl.fbm(off + Vector((5.1 * ts[i], k * 0.6, 0.0)), 1)
        if up + patch > 0.3:
            return kl.scale_color(LOG_MOSS, 0.85 + 0.25 * up)
        return kl.scale_color(LOG_BARK, 0.95 + 0.2 * (k % 2))

    last = kl.tube(mb, [p for p, _ in axis], [r for _, r in axis], sides, color,
                   radial_fn=lambda i, k: 1.0 + 0.09 * math.sin(2.4 * k + 11.0 * ts[i]))
    return [i - steps * sides for i in last], last


def _log_trunk(mb, form, bend, off, lod):
    """Tronco entero, partido en dos o rematado en horca según la variante."""
    end, r_end = _log_axis(form, bend, 1.0)
    start, r_start = _log_axis(form, bend, 0.0)
    if form["kind"] == "snapped":
        _, cut = _log_piece(mb, form, bend, off, lod, 0.0, LOG_SNAP, 4 if lod == 0 else 2)
        _broken_end(mb, cut, *_log_axis(form, bend, LOG_SNAP), 1, lod)
        t1 = LOG_SNAP + 0.05
        cut, tail = _log_piece(mb, form, bend, off, lod, t1, 1.0, 2 if lod == 0 else 1)
        _broken_end(mb, cut, *_log_axis(form, bend, t1), -1, lod)
    else:
        _, tail = _log_piece(mb, form, bend, off, lod, 0.0, 1.0, 6 if lod == 0 else 3)
    _broken_end(mb, tail, end, r_end, 1, lod)
    if form["kind"] == "forked":
        p, r = _log_axis(form, bend, 0.56)
        tip = Vector((0.46 * form["len"], -math.copysign(2.1, bend), 0.42 * r))
        knee = p.lerp(tip, 0.45) + Vector((0, 0.12 * tip.y, 0.25 * r))
        path = [p, knee, tip] if lod == 0 else [p, tip]
        kl.tube(mb, path, [0.75 * r, 0.6 * r, 0.42 * r] if lod == 0 else [0.75 * r, 0.42 * r],
                6 if lod == 0 else 4, lambda i, k: LOG_BARK if k % 3 else kl.scale_color(LOG_BARK, 1.3),
                cap_end=True)
    mb.parts.append({"kind": "log", "path": [start, end], "radii": [form["r"], r_end]})


def _root_plate(mb, form, roots, h, off, lod):
    """Cepellón levantado: torta de tierra rojiza y raíces en abanico."""
    x = -0.48 * form["len"]
    zc = 1.25 * form["r"]
    top = h - zc
    kl.blob(mb, (x, 0, max(zc, 0.55 * top)), (0.17 * top, 0.52 * top, 0.46 * top), LOG_SOIL, off,
            ("ring", 7, 3) if lod == 0 else ("ring", 5, 2), lump=0.3)
    hub = Vector((x, 0, zc))
    for i, q in enumerate(roots):
        out = Vector((-q["kick"], math.cos(q["a"]), math.sin(q["a"])))
        end = hub + out * (q["len"] * top)
        end.z = max(end.z, 0.05)
        knee = hub.lerp(end, 0.55) + Vector((-0.16 * top, 0.07 * top * (1 if i % 2 else -1), 0.08 * top))
        start = hub.lerp(end, 0.12) + Vector((0.1 * top, 0, 0))
        r = q["r"] * top
        path = [start, knee, end] if lod == 0 else [start, end]
        kl.tube(mb, path, [r, 0.7 * r, 0.22 * r] if lod == 0 else [r, 0.3 * r], 3,
                _plain(kl.scale_color(LOG_BARK, 1.0 + 0.15 * (i % 3))))


def _shelf_fungus(mb, form, bend, q, lod):
    """Hongo en repisa: medio disco con canto, clavado en el costado."""
    center, r = _log_axis(form, bend, q["t"])
    s = q["side"]
    root = center + Vector((0, s * 0.95 * r * math.cos(q["up"]), 0.95 * r * math.sin(q["up"])))
    size = q["size"]
    n = 4 if lod == 0 else 2
    rim = []
    for k in range(n + 1):
        a = math.pi * k / n
        rim.append(mb.vert(root + Vector((math.cos(a) * size, s * math.sin(a) * size, 0.12 * size))))
    hub, under = mb.vert(root + UP * (0.18 * size)), mb.vert(root - UP * (0.2 * size))
    color = FUNGUS[q["kind"]]
    for k in range(n):
        top = (hub, rim[k], rim[k + 1])
        mb.face(top if s > 0 else tuple(reversed(top)), color)
        if lod == 0:
            low = (under, rim[k + 1], rim[k])
            mb.face(low if s > 0 else tuple(reversed(low)), kl.scale_color(color, 0.8))


def _seedling(mb, base, q, lod):
    top = base + _dir(q["az"]) * (0.12 * q["h"]) + UP * (0.75 * q["h"])
    _spike(mb, base - UP * 0.04, top, 0.016, SEEDLING)
    count = 5 if lod == 0 else 2
    for k in range(count):
        az = q["az"] + math.tau * k / count
        along = (_dir(az) + UP * (0.45 if k % 2 else 0.1)).normalized()
        size = q["h"] * (0.62 if lod == 0 else 0.8)
        _leaf(mb, top - UP * (0.06 * q["h"] * k), along, size, 0.26 * size,
              kl.scale_color(SEEDLING, 0.8 + 0.12 * k))


def deadfall(rng, species, variant, lod):
    """Tronco caído a lo largo del eje X: cepellón de raíces en −X, musgo en
    la cara superior, hongos en repisa y plántulas que crecen encima."""
    form = LOG_FORMS[variant]
    mb, h, off = _start(species, variant, rng)
    bend = rng.uniform(0.15, 0.35) * rng.choice((-1, 1))
    n = form["roots"]
    roots = [{"a": math.radians(kl.lerp(-14.0, 194.0, i / (n - 1))) + rng.uniform(-0.08, 0.08),
              "len": 1.0 if i == n // 2 else rng.uniform(0.7, 0.98), "kick": rng.uniform(0.0, 0.3),
              "r": rng.uniform(0.10, 0.17)} for i in range(n)]
    # Repisas de hongos en grupos escalonados de tres, uno por costado.
    fungi = [{"t": 0.33 + 0.33 * (i // 3) + 0.028 * (i % 3) + rng.uniform(-0.005, 0.005),
              "side": -1 if i < 3 else 1, "up": (0.5, -0.15, 0.2)[i % 3],
              "size": (0.24, 0.42, 0.33)[i % 3] * rng.uniform(0.9, 1.15), "kind": (variant + i // 3) % 3}
             for i in range(form["fungi"])]
    seedlings = [{"t": 0.24 + 0.62 * (i + rng.uniform(0.2, 0.8)) / form["seedlings"],
                  "az": rng.uniform(0, math.tau), "h": rng.uniform(0.5, 0.85)}
                 for i in range(form["seedlings"])]
    stubs = [{"t": 0.55 + 0.24 * i, "az": rng.uniform(0.5, 1.0) * (1 if i else -1),
              "len": rng.uniform(0.7, 1.1)} for i in range(form["stubs"])]

    _log_trunk(mb, form, bend, off, lod)
    _root_plate(mb, form, roots, h, off, lod)
    for q in stubs:
        c, r = _log_axis(form, bend, q["t"])
        out = Vector((0.45, math.sin(q["az"]), math.cos(q["az"]))).normalized()
        kl.tube(mb, [c + out * (0.6 * r), c + out * (r + q["len"])], [0.34 * r, 0.14 * r],
                4 if lod == 0 else 3, _plain(kl.scale_color(LOG_BARK, 1.25)), cap_end=lod == 0)
    for q in fungi:
        _shelf_fungus(mb, form, bend, q, lod)
    for q in seedlings:
        c, r = _log_axis(form, bend, q["t"])
        _seedling(mb, c + UP * (0.95 * r), q, lod)
    mb.clamp_ground()
    mb.tone(0, 0.12, 1.1, off)
    return mb


# --------------------------------------------------------------------------
# Victoria regia
# --------------------------------------------------------------------------

LILY_FORMS = [{"radii": (1.05, 0.72, 0.88, 0.55, 0.62), "flowers": 1},
              {"radii": (1.2, 0.95, 0.6, 1.05, 0.5, 0.7, 0.56), "flowers": 2},
              {"radii": (0.9, 1.15, 0.78, 0.52, 0.98, 0.64), "flowers": 2}]


def _pack_pads(rng, radii):
    """Coloca los discos sin solaparse: cada uno se acerca al centro por un
    acimut al azar hasta quedar a un palmo del más próximo."""
    placed = []
    for i, r in enumerate(radii):
        az = i * GOLDEN + rng.uniform(-0.4, 0.4)
        dist = 0.0
        while any((_polar(az, dist, 0) - c).length < 1.08 * (r + q) + 0.06 for c, q in placed):
            dist += 0.04
        placed.append((_polar(az, dist, 0), r))
    center = sum((c for c, _ in placed), Vector((0, 0, 0))) / len(placed)
    return [(c - center, r) for c, r in placed]


def _lily_pad(mb, center, radius, slit, rim_h, color, lod):
    """Hoja circular con hendidura radial. El disco flota a 3,5 cm y el borde
    levantado, rojizo como el envés, baja hasta la lámina de agua."""
    n = 11 if lod == 0 else 5
    gap = 0.11
    disc, low, high = [], [], []
    for k in range(n + 1):
        d = _dir(slit + gap + (math.tau - 2 * gap) * k / n)
        disc.append(mb.vert(center + d * (0.985 * radius) + UP * 0.035))
        low.append(mb.vert(center + d * radius))
        high.append(mb.vert(center + d * (1.05 * radius) + UP * (rim_h * (1.0 - 0.45 * (k in (0, n))))))
    hub = mb.vert(center + _dir(slit) * (0.12 * radius) + UP * 0.035)
    for k in range(n):
        mb.face((hub, disc[k], disc[k + 1]), kl.scale_color(color, 1.0 if k % 2 else 0.88))
        mb.face((low[k], low[k + 1], high[k + 1], high[k]), kl.scale_color(LILY_RIM, 1.0 if k % 2 else 0.82))


def _lily_flower(mb, center, top, size, color, lod):
    """Flor de dos coronas de pétalos: la exterior abierta, la interior erguida."""
    base = center + UP * (0.35 * top)
    size = min(size, 0.86 * top)
    rings = [(7, 0.55, 1.0), (5, 1.7, 0.85)] if lod == 0 else [(3, 0.9, 1.0)]
    for r, (count, rise, scale) in enumerate(rings):
        for k in range(count):
            along = (_dir(math.tau * (k + 0.5 * r) / count) + UP * rise).normalized()
            _leaf(mb, base, along, scale * size, 0.26 * size, kl.scale_color(color, 1.0 - 0.1 * r), widest=0.55)
    _spike(mb, center + UP * 0.02, center + UP * top, 0.22 * size, LILY_HEART)


def waterlily(rng, species, variant, lod):
    """Balsa de victoria regia: hojas circulares de borde levantado que casi
    se tocan y una o dos flores entre ellas. z = 0 es la lámina de agua."""
    form = LILY_FORMS[variant]
    mb, h, off = _start(species, variant, rng, spread=(0.2, 0.42, 0.62))
    pads = [(c, r, rng.uniform(0, math.tau), rng.uniform(0.85, 1.12)) for c, r in _pack_pads(rng, form["radii"])]
    for i, (c, r, slit, tone) in enumerate(pads):
        _lily_pad(mb, c, r, slit, 0.07 + 0.07 * r, kl.scale_color(LILY_PAD, tone), lod)
    for i in range(form["flowers"]):
        a, b = pads[0], pads[i + 1]
        spot = a[0].lerp(b[0], a[1] / (a[1] + b[1]))
        _lily_flower(mb, spot, h * (1.0 if i == 0 else 0.86), 0.30, LILY_FLOWERS[(variant + i) % 3], lod)
    mb.tone(0, 0.08, 1.2, off)
    return mb


BUILDERS = {
    "tropical_liana": liana,
    "tropical_strangler": strangler,
    "tropical_acai": acai,
    "tropical_walking_palm": walking_palm,
    "tropical_treefern": treefern,
    "tropical_heliconia": heliconia,
    "tropical_aroid": aroid,
    "tropical_bamboo": bamboo,
    "tropical_deadfall": deadfall,
    "tropical_waterlily": waterlily,
}

if __name__ == "__main__":
    kl.run_family(BUILDERS)
