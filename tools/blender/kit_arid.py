"""Familia árida: sabina, mata de salvia y saguaro.

Uso: blender --background --factory-startup --python tools/blender/kit_arid.py [-- <carpeta>]
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mathutils import Vector  # noqa: E402

import kit_lib as kl  # noqa: E402

JUNIPER_BARK = (0.34, 0.27, 0.21)
JUNIPER_FOLIAGE = (0.15, 0.25, 0.19)
SAGE_FOLIAGE = (0.34, 0.47, 0.27)
CACTUS_GREEN = (0.22, 0.34, 0.17)


def _offset(rng):
    return Vector((rng.uniform(0, 100), rng.uniform(0, 100), rng.uniform(0, 100)))


def juniper(rng, species, variant, lod):
    """Sabina: varios troncos retorcidos que salen de la cepa y se abren
    tumbados, con matas de follaje compactas y aplanadas en sus puntas.
    Más ancha que alta, como las sabinas viejas de páramo."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    stems = [{"az": phase + i * 2.1 + rng.uniform(-0.35, 0.35),
              "reach": rng.uniform(0.3, 0.55), "top": rng.uniform(0.5, 0.8),
              "twist": rng.uniform(-1.0, 1.0)} for i in range(3)]
    sizes = [rng.uniform(0.8, 1.1) for _ in range(7)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    r0 = 0.06 * h
    ends = []
    mids = []
    for s in stems:
        d = Vector((math.cos(s["az"]), math.sin(s["az"]), 0.0))
        side = Vector((-d.y, d.x, 0.0)) * s["twist"]
        ctrl = [d * 0.03 * h,
                d * 0.12 * h * s["reach"] + side * 0.1 * h + Vector((0, 0, 0.25 * s["top"] * h)),
                d * 0.5 * h * s["reach"] - side * 0.1 * h + Vector((0, 0, 0.6 * s["top"] * h)),
                d * 0.75 * h * s["reach"] + Vector((0, 0, s["top"] * h))]
        steps = 3 if lod == 0 else 1
        path = kl.bezier_path(*ctrl, steps)
        radii = [r0 * (1.0 - 0.7 * i / steps) for i in range(steps + 1)]
        # Corteza en tiras: la cara alterna tono con el lado del tubo.
        kl.tube(mb, path, radii, 4 if lod == 0 else 3,
                lambda i, k: kl.scale_color(JUNIPER_BARK, 1.0 if k % 2 else 0.78), phase=s["twist"])
        ends.append(ctrl[3])
        mids.append(ctrl[2])
    mb.tone(0, 0.08, 2.0, off)

    # Follaje denso y bajo: matas en las puntas y a media rama, que tapan
    # casi todo el tronco salvo la cepa retorcida.
    first = len(mb.faces)
    # Icosaedro deformado: con esferas de anillos de 3 pisos cada mata
    # salía como un diamante tallado.
    shape = ("ico", 0) if lod == 0 else ("ring", 4, 2)
    centers = ends + mids + [Vector((0.0, 0.0, 0.5 * h))]
    for k, c in enumerate(centers):
        r = (0.3 if k < 3 else 0.26) * h * sizes[k]
        # Sin base plana: con ella cada mata se leía como una seta.
        kl.blob(mb, c, (r, r * 0.9, r * 0.62), JUNIPER_FOLIAGE, off + Vector((k * 4.3, 0, 0)),
                shape, lump=0.3, freq=1.4)
    mb.clamp_ground(0.0)
    mb.shade_vertical(first, 0.2 * h, h, dark=0.78, light=1.12, under=0.88)
    mb.tone(first, 0.08, 1.2, off)
    return mb


def sage(rng, species, variant, lod):
    """Mata de salvia/artemisa: cojín bajo de grupos gris verdosos, más
    ancho que alto, con el centro algo más alto."""
    h = kl.variant_height(species, variant, rng)
    off = _offset(rng)
    phase = rng.uniform(0, math.tau)
    clumps = [{"c": Vector((0.0, 0.0, 0.55 * h)), "r": 0.45 * h}]
    for i in range(7):
        az = phase + i * math.tau / 7 + rng.uniform(-0.3, 0.3)
        d = rng.uniform(0.4, 0.6) * h
        clumps.append({"c": Vector((math.cos(az) * d, math.sin(az) * d, rng.uniform(0.3, 0.45) * h)),
                       "r": rng.uniform(0.32, 0.42) * h})

    mb = kl.MeshBuilder()
    mb.target_height = h
    # Grupos solapados que forman un cojín continuo; el LOD1 conserva todos
    # (misma huella) como bipirámides.
    shape = ("ico", 0) if lod == 0 else ("ring", 4, 2)
    for k, c in enumerate(clumps):
        r = c["r"]
        kl.blob(mb, c["c"], (r, r * 0.92, r * 0.95), SAGE_FOLIAGE,
                off + Vector((k * 2.9, 0, 0)), shape, lump=0.3, freq=2.0)
    mb.clamp_ground(0.0)
    mb.shade_vertical(0, 0.0, h, dark=0.7, light=1.12, under=0.7)
    mb.tone(0, 0.10, 1.5, off)
    return mb


def _domed_tube(mb, path, radii, sides, color_fn, apex, radial_fn=None):
    last = kl.tube(mb, path, radii, sides, color_fn, radial_fn=radial_fn)
    tip = mb.vert(apex)
    for k in range(sides):
        mb.face((last[k], last[(k + 1) % sides], tip), kl.scale_color(CACTUS_GREEN, 1.15))


def saguaro(rng, species, variant, lod):
    """Saguaro: columna acanalada de punta redondeada con brazos que salen
    en horizontal y se doblan hacia arriba en codo."""
    h = kl.variant_height(species, variant, rng)
    phase = rng.uniform(0, math.tau)
    arms = [{"z": rng.uniform(0.32, 0.55), "az": phase + i * math.tau / (variant + 1) + rng.uniform(-0.4, 0.4),
             "out": rng.uniform(0.08, 0.12), "up": rng.uniform(0.18, 0.3)}
            for i in range(variant + 1)]

    mb = kl.MeshBuilder()
    mb.target_height = h
    r = max(0.045 * h, 0.2)
    ribbed = lod == 0

    def groove(_i, k):
        return kl.scale_color(CACTUS_GREEN, 0.72 if (ribbed and k % 2) else 1.0)

    def ribs(_i, k):
        return 0.84 if (ribbed and k % 2) else 1.0

    zs = [0.0, 0.2, 0.4, 0.6, 0.8, 0.93, 0.985] if lod == 0 else [0.0, 0.45, 0.93, 0.985]
    path = [Vector((0.0, 0.0, z * h)) for z in zs]
    radii = [r * (1.05 if z == 0.0 else 1.0) for z in zs[:-1]] + [r * 0.62]
    _domed_tube(mb, path, radii, 8 if lod == 0 else 5, groove, Vector((0, 0, h)), ribs)
    for a in arms:
        d = Vector((math.cos(a["az"]), math.sin(a["az"]), 0.0))
        z0 = a["z"] * h
        out = r + a["out"] * h
        up = min(a["up"] * h, 0.88 * h - z0)
        ctrl = [Vector((0, 0, z0)), d * out * 0.85 + Vector((0, 0, z0)),
                d * out + Vector((0, 0, z0 + up * 0.2)), d * out + Vector((0, 0, z0 + up))]
        steps = 3 if lod == 0 else 2
        arm_r = 0.7 * r
        _domed_tube(mb, kl.bezier_path(*ctrl, steps), [arm_r] * (steps + 1),
                    6 if lod == 0 else 3, groove, ctrl[3] + Vector((0, 0, arm_r * 0.8)), ribs)
    mb.shade_vertical(0, 0.0, h, dark=0.85, light=1.08, under=0.85)
    return mb


BUILDERS = {
    "juniper": juniper,
    "shrub_sage": sage,
    "cactus_saguaro": saguaro,
}

if __name__ == "__main__":
    kl.run_family(BUILDERS)
