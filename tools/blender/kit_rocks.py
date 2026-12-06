"""Familia de rocas: bloque anguloso y losa.

Las rocas son envolventes convexas de nubes de puntos sobre una caja
redondeada: las caras salen planas y con aristas vivas, como roca partida
por diaclasas, en vez de la esfera abollada de los modelos antiguos.

Uso: blender --background --factory-startup --python tools/blender/kit_rocks.py [-- <carpeta>]
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mathutils import Matrix, Vector  # noqa: E402

import kit_lib as kl  # noqa: E402

ROCK = (0.42, 0.41, 0.39)


def _box_points(rng, count, radii, boxiness):
    """Puntos en la superficie de una caja redondeada con radios dados."""
    pts = []
    for _ in range(count):
        d = Vector((rng.gauss(0, 1), rng.gauss(0, 1), rng.gauss(0, 1))).normalized()
        m = max(abs(d.x), abs(d.y), abs(d.z))
        q = d.lerp(d / m, boxiness) * rng.uniform(0.88, 1.04)
        pts.append(Vector((q.x * radii[0], q.y * radii[1], q.z * radii[2])))
    return pts


def _hull_into(mb, points, off):
    verts, faces = kl.convex_hull(points)
    base = len(mb.verts)
    for v in verts:
        mb.vert(v)
    start = len(mb.faces)
    for f in faces:
        mb.face(tuple(base + i for i in f), ROCK)
    lo, hi = mb.bounds()
    mb.shade_vertical(start, lo.z, hi.z, dark=0.8, light=1.08, under=0.85)
    mb.tone(start, 0.12, 0.9, off)


def _rock(rng, points, lod, lod1_points):
    off = Vector((rng.uniform(0, 100), rng.uniform(0, 100), rng.uniform(0, 100)))
    if lod == 1:
        hull_verts, _ = kl.convex_hull(points)
        points = kl.farthest_points(hull_verts, lod1_points)
    mb = kl.MeshBuilder()
    _hull_into(mb, points, off)
    return mb


def boulder(rng, species, variant, lod):
    """Bloque de roca: caja redondeada irregular, base cortada en plano
    (asentada en el suelo) y algo girada."""
    h = kl.variant_height(species, variant, rng)
    radii = (1.0, rng.uniform(0.7, 0.95), rng.uniform(0.75, 1.0))
    pts = _box_points(rng, 72, radii, rng.uniform(0.35, 0.75))
    rot = (Matrix.Rotation(rng.uniform(0, math.tau), 3, "Z")
           @ Matrix.Rotation(rng.uniform(-0.25, 0.25), 3, "X"))
    pts = [rot @ p for p in pts]
    floor = -0.7 * radii[2]
    pts = [Vector((p.x, p.y, max(p.z, floor))) for p in pts]
    mb = _rock(rng, pts, lod, 16)
    mb.target_height = h
    return mb


def slab(rng, species, variant, lod):
    """Losa: placa de roca tabular, varias veces más larga que gruesa,
    inclinada como si se hubiera desprendido de un estrato."""
    h = kl.variant_height(species, variant, rng)
    length = rng.uniform(5.0, 7.0)
    radii = (0.5 * length, 0.5 * length * rng.uniform(0.55, 0.8), 0.5)
    pts = _box_points(rng, 40, radii, rng.uniform(0.75, 0.9))
    rot = (Matrix.Rotation(rng.uniform(0, math.tau), 3, "Z")
           @ Matrix.Rotation(math.radians(rng.uniform(5, 14)), 3, "X"))
    pts = [rot @ p for p in pts]
    floor = min(p.z for p in pts) + 0.25
    pts = [Vector((p.x, p.y, max(p.z, floor))) for p in pts]
    mb = _rock(rng, pts, lod, 10)
    mb.target_height = h
    return mb


BUILDERS = {
    "boulder": boulder,
    "rock_slab": slab,
}

if __name__ == "__main__":
    kl.run_family(BUILDERS)
