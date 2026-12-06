"""Familia templada: abeto, pino, roble, abedul y tronco muerto.

Uso: blender --background --factory-startup --python tools/blender/kit_trees.py [-- <carpeta>]
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mathutils import Vector  # noqa: E402

import kit_lib as kl  # noqa: E402

BARK = (0.30, 0.24, 0.19)
PINE_BARK_UPPER = (0.42, 0.24, 0.14)
SPRUCE_NEEDLE = (0.12, 0.27, 0.16)
PINE_NEEDLE = (0.17, 0.35, 0.18)
OAK_LEAF = (0.28, 0.48, 0.20)
BIRCH_LEAF = (0.40, 0.56, 0.20)
BIRCH_BARK = (0.86, 0.84, 0.78)
BIRCH_MARK = (0.10, 0.09, 0.09)
SNAG_WOOD = (0.44, 0.41, 0.38)


def _offset(rng):
    return Vector((rng.uniform(0, 100), rng.uniform(0, 100), rng.uniform(0, 100)))


def _bezier_point(ctrl, t):
    p0, p1, p2, p3 = ctrl
    u = 1.0 - t
    return p0 * u ** 3 + p1 * 3 * u * u * t + p2 * 3 * u * t * t + p3 * t ** 3


def _const(color):
    return lambda _i, _k: color


def _bark_gradient(lower, upper, steps):
    return lambda i, _k: kl.mix_color(lower, upper, i / max(steps - 1, 1))


def spruce(rng, species, variant, lod):
    """Abeto: cono estrecho de pisos con el borde estrellado y caído (las
    ramas de Picea cuelgan en las puntas), copa casi hasta el suelo."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    width = rng.uniform(0.15, 0.18)
    crown_base = h * rng.uniform(0.07, 0.12)
    lean = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0.0)) * 0.012 * h
    phase0 = rng.uniform(0, math.tau)

    mb = kl.MeshBuilder()
    mb.target_height = h

    def axis(z):
        return lean * (z / h) ** 1.5 + Vector((0.0, 0.0, z))

    r0 = 0.022 * h
    trunk_top = crown_base + 0.3 * (h - crown_base)
    if lod == 0:
        path = [axis(0.0), axis(trunk_top * 0.5), axis(trunk_top)]
        radii = [r0 * 1.35, r0, r0 * 0.55]
    else:
        path = [axis(0.0), axis(trunk_top)]
        radii = [r0 * 1.3, r0 * 0.55]
    kl.tube(mb, path, radii, 6 if lod == 0 else 4, _const(BARK))
    mb.tone(0, 0.10, 1.3, off)

    tiers = 8 if lod == 0 else 4
    tips = 9 if lod == 0 else 6
    first = len(mb.faces)
    span = h - crown_base
    for t in range(tiers):
        z_b = crown_base + span * 0.9 * t / tiers
        z_t = h if t == tiers - 1 else z_b + span / tiers * 1.9
        tier_h = z_t - z_b
        u = (z_b - crown_base) / span
        radius = width * h * (1.0 - u) ** 0.92
        phase = phase0 + math.tau * kl.fbm(Vector((u * 3.1, 0.0, 0.0)) + off, 1)
        ring = []
        for j in range(2 * tips):
            a = phase + math.pi * j / tips
            d = Vector((math.cos(a), math.sin(a), 0.0))
            tip = j % 2 == 0
            r = radius * (1.0 if tip else 0.6) * (1.0 + 0.14 * kl.fbm(d * 1.7 + off + Vector((0, 0, u * 4)), 1))
            z = z_b - 0.10 * tier_h if tip else z_b + 0.12 * tier_h
            ring.append(mb.vert(axis(z) + d * r))
        apex = mb.vert(axis(z_t))
        under = mb.vert(axis(z_b + 0.35 * tier_h))
        for j in range(2 * tips):
            a, b = ring[j], ring[(j + 1) % (2 * tips)]
            mb.face((apex, a, b), SPRUCE_NEEDLE)
            mb.face((under, b, a), SPRUCE_NEEDLE)
    mb.shade_vertical(first, crown_base, h, dark=0.72, light=1.12, under=0.7)
    mb.tone(first, 0.07, 0.9, off)
    return mb


def pine(rng, species, variant, lod):
    """Pino silvestre: fuste alto y desnudo, algo curvado, con copa abierta
    de almohadillas planas al final de pocas ramas gruesas."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    lean_dir = rng.uniform(0, math.tau)
    lean = 0.07 * h * rng.uniform(0.4, 1.0)
    ld = Vector((math.cos(lean_dir), math.sin(lean_dir), 0.0))
    ctrl = [Vector((0.0, 0.0, 0.0)), Vector((0.0, 0.0, 0.3 * h)),
            ld * lean * 0.6 + Vector((0.0, 0.0, 0.58 * h)),
            ld * lean + Vector((0.0, 0.0, 0.8 * h))]
    n_branches = rng.randint(3, 5)
    branches = []
    for i in range(n_branches):
        branches.append({
            "t": rng.uniform(0.68, 0.94),
            "az": lean_dir + math.pi + i * 2.39996 + rng.uniform(-0.4, 0.4),
            "len": rng.uniform(0.13, 0.22) * h,
            "rise": rng.uniform(0.2, 0.55),
            "pad": rng.uniform(0.75, 1.0),
        })

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = 0.022 * h
    steps = 4 if lod == 0 else 2
    path = kl.bezier_path(*ctrl, steps)
    radii = [r0 * (1.3 if i == 0 else 1.0 - 0.6 * i / steps) for i in range(steps + 1)]
    kl.tube(mb, path, radii, 6 if lod == 0 else 4, _bark_gradient(BARK, PINE_BARK_UPPER, steps))
    for b in branches:
        start = _bezier_point(ctrl, b["t"])
        d = Vector((math.cos(b["az"]), math.sin(b["az"]), b["rise"])).normalized()
        end = start + d * b["len"]
        kl.tube(mb, [start, end], [r0 * 0.4, r0 * 0.15], 4 if lod == 0 else 3,
                _const(PINE_BARK_UPPER))
    mb.tone(0, 0.10, 1.1, off)

    shape = ("ico", 1) if lod == 0 else ("ring", 6, 3)
    first = len(mb.faces)
    top = ctrl[3]
    kl.blob(mb, top + Vector((0.0, 0.0, 0.05 * h)), (0.15 * h, 0.14 * h, 0.07 * h),
            PINE_NEEDLE, off, shape, lump=0.28, flat_bottom=0.45)
    for k, b in enumerate(branches):
        start = _bezier_point(ctrl, b["t"])
        d = Vector((math.cos(b["az"]), math.sin(b["az"]), b["rise"])).normalized()
        c = start + d * b["len"] + Vector((0.0, 0.0, 0.03 * h))
        s = b["pad"]
        kl.blob(mb, c, (0.13 * h * s, 0.115 * h * s, 0.055 * h * s), PINE_NEEDLE,
                off + Vector((k * 7.3, 0, 0)), shape, lump=0.3, flat_bottom=0.45)
    mb.shade_vertical(first, 0.55 * h, h, dark=0.7, light=1.12, under=0.72)
    mb.tone(first, 0.07, 0.8, off)
    return mb


def oak(rng, species, variant, lod):
    """Roble: tronco corto y grueso que se abre en cuatro brazos y copa
    redonda más ancha que alta, hecha de grupos de follaje con base plana."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    trunk_h = rng.uniform(0.26, 0.34) * h
    r0 = 0.04 * h
    tilt = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0.0)) * 0.03 * h
    phase = rng.uniform(0, math.tau)
    limbs = [{"az": phase + i * math.pi / 2 + rng.uniform(-0.3, 0.3),
              "reach": rng.uniform(0.22, 0.3), "z": rng.uniform(0.55, 0.66)}
             for i in range(4)]
    half_w = 0.27 * h * rng.uniform(0.92, 1.05)
    periph = [{"az": phase + 0.6 + k * math.tau / 5 + rng.uniform(-0.25, 0.25),
               "d": rng.uniform(0.85, 1.05), "dz": rng.uniform(-0.07, 0.06),
               "r": rng.uniform(0.18, 0.22)} for k in range(5)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    top = tilt + Vector((0.0, 0.0, trunk_h))
    if lod == 0:
        path = [Vector((0, 0, 0)), tilt * 0.4 + Vector((0, 0, trunk_h * 0.5)), top]
        radii = [r0 * 1.45, r0 * 1.0, r0 * 0.9]
    else:
        path = [Vector((0, 0, 0)), top]
        radii = [r0 * 1.35, r0 * 0.9]
    kl.tube(mb, path, radii, 7 if lod == 0 else 5, _const(BARK))
    for limb in limbs:
        d = Vector((math.cos(limb["az"]), math.sin(limb["az"]), 0.0))
        end = d * limb["reach"] * h + Vector((0.0, 0.0, limb["z"] * h))
        ctrl = [top, top + d * 0.05 * h + Vector((0, 0, 0.08 * h)),
                end - d * 0.05 * h - Vector((0, 0, 0.06 * h)), end]
        limb_r = [r0 * 0.6, r0 * 0.4, r0 * 0.22] if lod == 0 else [r0 * 0.6, r0 * 0.22]
        kl.tube(mb, kl.bezier_path(*ctrl, 2 if lod == 0 else 1), limb_r,
                4 if lod == 0 else 3, _const(BARK))
    mb.tone(0, 0.10, 1.2, off)

    shape = ("ico", 1) if lod == 0 else ("ring", 6, 3)
    first = len(mb.faces)
    c = Vector((0.0, 0.0, 0.66 * h))
    kl.blob(mb, c + Vector((0, 0, 0.06 * h)), (0.3 * h, 0.29 * h, 0.24 * h), OAK_LEAF,
            off, shape, lump=0.22, flat_bottom=0.55)
    for k, p in enumerate(periph):
        d = Vector((math.cos(p["az"]), math.sin(p["az"]), 0.0))
        pc = c + d * half_w * p["d"] + Vector((0.0, 0.0, p["dz"] * h))
        r = p["r"] * h
        kl.blob(mb, pc, (r, r * 0.95, r * 0.78), OAK_LEAF, off + Vector((0, k * 5.1, 0)),
                shape, lump=0.25, flat_bottom=0.5)
    mb.shade_vertical(first, 0.42 * h, h, dark=0.68, light=1.1, under=0.75)
    mb.tone(first, 0.07, 0.6, off)
    return mb


def birch(rng, species, variant, lod):
    """Abedul: fuste esbelto y blanco con manchas negras, algo sinuoso, y
    copa estrecha y aireada de grupos alargados que dejan ver el tronco."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    sway = [Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0.0)) * 0.03 * h for _ in range(2)]
    ctrl = [Vector((0, 0, 0)), sway[0] + Vector((0, 0, 0.35 * h)),
            sway[1] + Vector((0, 0, 0.7 * h)), sway[0] * 0.5 + Vector((0, 0, 0.95 * h))]
    # Copa de muchos grupos pequeños repartidos en espiral alrededor del fuste
    # (no apilados en el eje): silueta ovalada, deshilachada y con huecos.
    clumps = [{"t": 0.42 + 0.08 * k + rng.uniform(-0.02, 0.02),
               "az": k * 2.39996 + rng.uniform(-0.5, 0.5),
               "d": rng.uniform(0.04, 0.07) * (1.0 - 0.5 * k / 6),
               "r": rng.uniform(0.9, 1.1)} for k in range(7)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = 0.016 * h
    steps = 6 if lod == 0 else 3
    path = kl.bezier_path(*ctrl, steps)
    radii = [r0 * (1.25 if i == 0 else 1.0 - 0.65 * i / steps) for i in range(steps + 1)]
    kl.tube(mb, path, radii, 6 if lod == 0 else 4, _const(BIRCH_BARK))
    # Lenticelas y grietas negras del abedul: manchas por ruido en la cara;
    # la base del fuste se agrieta y oscurece.
    for fi in range(len(mb.faces)):
        p = mb.face_center(fi)
        mark = kl.fbm(Vector((p.x * 0.4, p.y * 0.4, p.z * 1.9)) + off, 1)
        if p.z < 0.09 * h:
            mb.colors[fi] = kl.mix_color(BIRCH_BARK, BIRCH_MARK, 0.65)
        elif mark > 0.38:
            mb.colors[fi] = BIRCH_MARK
    mb.tone(0, 0.06, 1.0, off)

    shape = ("ring", 7, 5) if lod == 0 else ("ring", 5, 3)
    first = len(mb.faces)
    for k, c in enumerate(clumps):
        axis = _bezier_point(ctrl, min(c["t"] / 0.95, 1.0))
        d = Vector((math.cos(c["az"]), math.sin(c["az"]), 0.0))
        size = (1.0 - 0.45 * k / 6) * c["r"]
        r = 0.105 * h * size
        # Grupos solapados (separación vertical menor que su alto) para que la
        # copa sea un óvalo continuo; cuelgan un poco bajo su inserción.
        kl.blob(mb, axis + d * c["d"] * h - Vector((0, 0, 0.02 * h)), (r, r * 0.9, r * 1.4),
                BIRCH_LEAF, off + Vector((k * 3.7, 0, 0)), shape, lump=0.3, freq=2.0)
    mb.shade_vertical(first, 0.35 * h, h, dark=0.74, light=1.1, under=0.8)
    mb.tone(first, 0.08, 0.9, off)
    return mb


def snag(rng, species, variant, lod):
    """Tronco muerto en pie: fuste blanqueado con la punta partida en
    astillas y unas pocas ramas secas rotas apuntando hacia arriba."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    lean = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), 0.0)) * 0.05 * h
    ctrl = [Vector((0, 0, 0)), Vector((0, 0, 0.35 * h)), lean * 0.6 + Vector((0, 0, 0.7 * h)),
            lean + Vector((0, 0, 0.95 * h))]
    n_br = rng.randint(3, 5)
    branches = [{"t": rng.uniform(0.35, 0.85), "az": i * 2.39996 + rng.uniform(-0.5, 0.5),
                 "up": rng.uniform(0.45, 1.1), "len": rng.uniform(0.1, 0.26) * h,
                 "twig": rng.uniform(-0.9, 0.9)} for i in range(n_br)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = max(0.04 * h, 0.18)
    steps = 4 if lod == 0 else 2
    sides = 7 if lod == 0 else 5
    path = kl.bezier_path(*ctrl, steps)
    radii = [r0 * (1.3 if i == 0 else 1.0 - 0.45 * i / steps) for i in range(steps + 1)]
    last = kl.tube(mb, path, radii, sides, _const(SNAG_WOOD))
    # Punta partida: el último anillo sube y baja en astillas y la tapa se
    # hunde hacia el centro.
    for k, vi in enumerate(last):
        v = mb.verts[vi]
        spike = 0.06 * h * (0.5 + 0.5 * kl.fbm(Vector((v.x * 3, v.y * 3, 0.0)) + off, 1))
        v.z += spike if k % 2 == 0 else -0.25 * spike
    hollow = mb.vert(path[-1] - Vector((0, 0, 0.02 * h)))
    for k in range(sides):
        mb.face((hollow, last[k], last[(k + 1) % sides]), kl.scale_color(SNAG_WOOD, 0.55))
    for b in branches:
        start = _bezier_point(ctrl, b["t"])
        d = Vector((math.cos(b["az"]), math.sin(b["az"]), b["up"])).normalized()
        end = start + d * b["len"]
        local_r = r0 * (1.0 - 0.45 * b["t"])
        mid = start + d * b["len"] * 0.5 + Vector((0, 0, -0.01 * h))
        pts = [start, mid, end] if lod == 0 else [start, end]
        rad = [local_r * 0.42, local_r * 0.25, 0.03][: len(pts)] if lod == 0 else [local_r * 0.42, 0.03]
        kl.tube(mb, pts, rad, 4 if lod == 0 else 3, _const(SNAG_WOOD))
        if lod == 0:
            side = Vector((-d.y, d.x, 0.0)) * b["twig"]
            twig_end = mid + (d + side + Vector((0, 0, 0.4))).normalized() * b["len"] * 0.45
            kl.tube(mb, [mid, twig_end], [local_r * 0.16, 0.02], 3, _const(SNAG_WOOD))
    mb.tone(0, 0.13, 1.4, off)
    mb.shade_vertical(0, 0.0, h, dark=0.82, light=1.05, under=0.9)
    return mb


BUILDERS = {
    "conifer_spruce": spruce,
    "conifer_pine": pine,
    "broadleaf_oak": oak,
    "broadleaf_birch": birch,
    "dead_snag": snag,
}

if __name__ == "__main__":
    kl.run_family(BUILDERS)
