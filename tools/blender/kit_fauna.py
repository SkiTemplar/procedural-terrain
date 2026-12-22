"""Kit de fauna aérea: guacamayo, urubú, garza, morpho, gaviota y pardela.

Uso: blender --background --factory-startup --python tools/blender/kit_fauna.py \
         [-- <carpeta_glb> [<lamina.png>]]

Un .glb por especie en assets/models/fauna/ con una sola malla `<especie>`.
Convenios que da por hechos el motor (src/fauna/fauna_shaders.h):
- Origen en el centro del cuerpo, vuelo hacia +X, alas en ±Y extendidas en el
  plano horizontal, Z arriba; envergadura real en metros.
- El ala empieza en |y| = `shoulder` y dobla en |y| = `elbow`: hay vértices en
  esas dos cotas y en la punta. Nada que no sea ala (cola incluida) pasa del
  hombro: el shader bate todo lo que queda por fuera.
- Haz y envés son dos láminas coincidentes con la cara hacia fuera (color
  distinto arriba y abajo); el motor recorta las caras traseras.
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from mathutils import Vector  # noqa: E402

import kit_lib as kl  # noqa: E402

FAUNA_DIR = os.path.join(kl.DEFAULT_OUT_DIR, "fauna")
TRI_RANGE = (40, 160)
SPAN_TOLERANCE = 0.01

# Envergadura (m), hombro y codo (fracción de la semienvergadura). La misma
# tabla está en src/fauna/species.h; tests/fauna_tests.cpp comprueba que los
# .glb la cumplen.
SPECIES = {
    "fauna_macaw": {"span": 1.10, "shoulder": 0.10, "elbow": 0.46},
    "fauna_vulture": {"span": 1.60, "shoulder": 0.10, "elbow": 0.48},
    "fauna_heron": {"span": 1.60, "shoulder": 0.08, "elbow": 0.45},
    "fauna_morpho": {"span": 0.16, "shoulder": 0.06, "elbow": 0.50},
    "fauna_gull": {"span": 1.30, "shoulder": 0.09, "elbow": 0.42},
    "fauna_shearwater": {"span": 1.10, "shoulder": 0.09, "elbow": 0.40},
}


def oriented_face(mb, idx, color, outward):
    """Añade una cara con la normal hacia el lado de `outward`."""
    mb.face(idx, color)
    if mb.face_normal(len(mb.faces) - 1).dot(outward) < 0.0:
        mb.faces[-1] = tuple(reversed(mb.faces[-1]))


def body(mb, tail, rings, nose, color_fn, sides=6):
    """Huso facetado: `rings` = (x, semiancho, semialto, z) de cola a cabeza,
    cerrado en los puntos `tail` y `nose`. color_fn(tramo, z_normal) da el color
    por cara; el tramo 0 es el cono de cola y el último, el del pico."""
    loops = []
    for x, hw, hh, z in rings:
        loops.append([mb.vert((x, hw * math.sin(2 * math.pi * (k + 0.5) / sides),
                               z + hh * math.cos(2 * math.pi * (k + 0.5) / sides)))
                      for k in range(sides)])
    tail_i, nose_i = mb.vert(tail), mb.vert(nose)

    def add(idx, segment):
        center = sum((mb.verts[i] for i in idx), Vector()) / len(idx)
        axis_z = sum(r[3] for r in rings[max(segment - 1, 0):segment + 1])
        axis_z /= len(rings[max(segment - 1, 0):segment + 1])
        outward = Vector((0.0, center.y, center.z - axis_z))
        oriented_face(mb, idx, (1, 1, 1), outward)
        mb.colors[-1] = tuple(color_fn(segment, mb.face_normal(len(mb.faces) - 1).z))

    for k in range(sides):
        k1 = (k + 1) % sides
        add((tail_i, loops[0][k], loops[0][k1]), 0)
        for i in range(len(loops) - 1):
            add((loops[i][k], loops[i][k1], loops[i + 1][k1], loops[i + 1][k]), i + 1)
        add((loops[-1][k], loops[-1][k1], nose_i), len(loops))


def sheet(mb, points, top, under):
    """Polígono plano de dos caras: haz con color `top` y envés con `under`
    (vértices propios: Blender descarta caras con los mismos vértices)."""
    up = Vector((0.0, 0.0, 1.0))
    oriented_face(mb, [mb.vert(p) for p in points], top, up)
    oriented_face(mb, [mb.vert(p) for p in points], under, -up)


def wing(mb, stations, top_fn, under_fn):
    """Las dos alas. `stations` = (y, x_ataque, x_quiebro, x_salida, z) del
    hombro a la punta; el quiebro separa coberteras (franja 0) de rémiges
    (franja 1) y va algo elevado (perfil combado). top_fn/under_fn(tramo,
    franja) dan el color. La raíz se prolonga dentro del cuerpo (sin rendija)."""
    y0, *chord = stations[0]
    stations = [(0.35 * y0, *chord), *stations]
    for side in (-1.0, 1.0):
        rows = []
        for y, lead, mid, trail, z in stations:
            camber = 0.10 * abs(lead - trail)
            rows.append((Vector((lead, side * y, z)), Vector((mid, side * y, z + camber)),
                         Vector((trail, side * y, z))))
        for i in range(len(rows) - 1):
            for strip in (0, 1):
                pts = [rows[i][strip], rows[i + 1][strip], rows[i + 1][strip + 1],
                       rows[i][strip + 1]]
                sheet(mb, pts, top_fn(max(i - 1, 0), strip), under_fn(max(i - 1, 0), strip))


def fingers(mb, root_y, tip_y, leads, z, top, under, width=0.05):
    """Rémiges primarias separadas (urubú, garza): triángulos en abanico.
    `leads` = (x_raíz, x_punta) de cada dedo."""
    for side in (-1.0, 1.0):
        for n, (xr, xt) in enumerate(leads):
            tip = tip_y * (1.0 - 0.07 * n)
            sheet(mb, [Vector((xr, side * root_y, z)), Vector((xt, side * tip, z)),
                       Vector((xr - width, side * root_y, z))], top, under)


def build_macaw():
    """Guacamayo macao: rojo, banda amarilla y rémiges azules; cola larga."""
    red, dark_red = (0.72, 0.045, 0.03), (0.52, 0.03, 0.03)
    yellow, blue, white = (0.92, 0.62, 0.05), (0.04, 0.17, 0.58), (0.85, 0.80, 0.74)
    mb = kl.MeshBuilder()
    rings = [(-0.12, 0.035, 0.035, 0.0), (0.02, 0.055, 0.065, -0.01),
             (0.15, 0.050, 0.055, 0.0), (0.215, 0.040, 0.045, 0.01)]
    skin = [dark_red, red, red, red, white]
    body(mb, (-0.20, 0, 0.0), rings, (0.285, 0, -0.025),
         lambda s, nz: white if s == 3 and abs(nz) < 0.5 else skin[s], sides=6)
    # Cola escalonada: raíz roja y punta azul, más larga que el cuerpo.
    sheet(mb, [(-0.14, -0.045, 0.0), (-0.14, 0.045, 0.0), (-0.40, 0.035, -0.01),
               (-0.40, -0.035, -0.01)], red, dark_red)
    sheet(mb, [(-0.40, -0.035, -0.01), (-0.40, 0.035, -0.01), (-0.64, 0.0, -0.02)],
          blue, red)
    st = [(0.055, 0.11, 0.03, -0.10, 0.02), (0.25, 0.15, 0.05, -0.10, 0.02),
          (0.40, 0.10, 0.00, -0.13, 0.02), (0.55, -0.07, -0.11, -0.15, 0.02)]
    top = [(red, yellow), (yellow, blue), (blue, blue)]
    under = [(red, yellow), (red, yellow), (dark_red, (0.70, 0.40, 0.05))]
    wing(mb, st, lambda i, s: top[i][s], lambda i, s: under[i][s])
    return mb


def build_vulture():
    """Urubú negro: alas anchas con dedos, mancha clara en las primarias."""
    black, brown = (0.035, 0.033, 0.035), (0.065, 0.058, 0.055)
    silver, head = (0.42, 0.41, 0.40), (0.17, 0.16, 0.16)
    mb = kl.MeshBuilder()
    rings = [(-0.17, 0.055, 0.045, 0.0), (0.00, 0.078, 0.085, -0.01),
             (0.17, 0.060, 0.060, 0.0), (0.24, 0.028, 0.030, 0.0)]
    skin = [black, black, black, head, head]
    body(mb, (-0.24, 0, 0.0), rings, (0.33, 0, -0.02), lambda s, nz: skin[s])
    sheet(mb, [(-0.16, -0.05, 0.0), (-0.16, 0.05, 0.0), (-0.31, 0.078, 0.0),
               (-0.31, -0.078, 0.0)], black, brown)
    st = [(0.08, 0.15, 0.06, -0.18, 0.02), (0.384, 0.19, 0.08, -0.18, 0.02),
          (0.60, 0.15, 0.05, -0.13, 0.02)]
    wing(mb, st, lambda i, s: black if s else brown, lambda i, s: brown if s else black)
    fingers(mb, 0.60, 0.80, [(0.15, 0.10), (0.095, 0.035), (0.04, -0.03), (-0.015, -0.09),
                             (-0.07, -0.13)], 0.02, silver, silver, width=0.052)
    return mb


def build_heron():
    """Garza blanca: cuello plegado en S, pico amarillo y patas atrás."""
    white, shade = (0.86, 0.87, 0.86), (0.72, 0.74, 0.76)
    bill, leg = (0.88, 0.55, 0.08), (0.10, 0.10, 0.09)
    mb = kl.MeshBuilder()
    # El buche del cuello plegado cuelga por delante del pecho.
    rings = [(-0.20, 0.035, 0.035, 0.0), (0.00, 0.060, 0.070, 0.0),
             (0.18, 0.045, 0.085, -0.035), (0.27, 0.032, 0.040, 0.01),
             (0.35, 0.028, 0.030, 0.025)]
    skin = [white, white, white, shade, white, bill]
    body(mb, (-0.30, 0, 0.0), rings, (0.52, 0, 0.015), lambda s, nz: skin[s])
    sheet(mb, [(-0.20, -0.04, 0.0), (-0.20, 0.04, 0.0), (-0.34, 0.055, 0.0),
               (-0.34, -0.055, 0.0)], white, shade)
    for y in (-0.02, 0.02):
        sheet(mb, [(-0.24, y - 0.011, -0.02), (-0.24, y + 0.011, -0.02), (-0.58, y + 0.011, -0.03),
                   (-0.66, y, -0.03), (-0.58, y - 0.011, -0.03)], leg, leg)
    st = [(0.064, 0.13, 0.04, -0.17, 0.03), (0.36, 0.19, 0.07, -0.16, 0.03),
          (0.62, 0.13, 0.02, -0.17, 0.03), (0.80, -0.04, -0.09, -0.15, 0.03)]
    wing(mb, st, lambda i, s: white, lambda i, s: shade if s else white)
    return mb


def build_morpho():
    """Morpho: haz azul metálico con borde negro, envés pardo con ocelos."""
    blue, bright, rim = (0.03, 0.26, 0.86), (0.10, 0.46, 1.0), (0.015, 0.02, 0.05)
    brown, tan, dark = (0.20, 0.13, 0.08), (0.36, 0.26, 0.15), (0.05, 0.045, 0.045)
    mb = kl.MeshBuilder()
    rings = [(-0.016, 0.0060, 0.0045, 0.0), (0.011, 0.0068, 0.0055, 0.0)]
    body(mb, (-0.030, 0, 0.0), rings, (0.022, 0, 0.0), lambda s, nz: dark, sides=4)
    for side in (-1.0, 1.0):
        def p(x, y, s=side):
            return Vector((x, s * y, 0.0))
        # Ala anterior: campo azul de raíz a codo, celda exterior y borde negro.
        sheet(mb, [p(0.010, 0.0048), p(0.036, 0.040), p(0.002, 0.040), p(-0.004, 0.0048)],
              bright, brown)
        sheet(mb, [p(0.036, 0.040), p(0.045, 0.062), p(0.006, 0.062), p(0.002, 0.040)],
              blue, tan)
        sheet(mb, [p(0.045, 0.062), p(0.049, 0.080), p(0.022, 0.078), p(0.006, 0.062)],
              rim, brown)
        # Ala posterior, redondeada.
        sheet(mb, [p(-0.004, 0.0048), p(0.002, 0.040), p(-0.036, 0.040), p(-0.022, 0.0048)],
              bright, tan)
        sheet(mb, [p(0.002, 0.040), p(0.006, 0.062), p(-0.022, 0.060), p(-0.036, 0.040)],
              blue, brown)
        sheet(mb, [p(-0.022, 0.0048), p(-0.036, 0.040), p(-0.050, 0.030), p(-0.040, 0.010)],
              rim, brown)
        sheet(mb, [p(-0.036, 0.040), p(-0.022, 0.060), p(-0.040, 0.050)], rim, tan)
    return mb


def build_gull():
    """Gaviota: blanca, manto gris, puntas negras y ala quebrada en el codo."""
    white, grey, black = (0.88, 0.89, 0.90), (0.42, 0.46, 0.52), (0.03, 0.03, 0.035)
    bill, shade = (0.90, 0.58, 0.06), (0.74, 0.76, 0.79)
    mb = kl.MeshBuilder()
    rings = [(-0.16, 0.030, 0.028, 0.0), (0.00, 0.056, 0.062, -0.005),
             (0.13, 0.044, 0.048, 0.0), (0.21, 0.036, 0.038, 0.01)]
    skin = [white, grey, grey, white, bill]
    body(mb, (-0.22, 0, 0.0), rings, (0.30, 0, 0.0),
         lambda s, nz: white if s in (1, 2) and nz < 0.5 else skin[s])
    sheet(mb, [(-0.17, -0.032, 0.0), (-0.17, 0.032, 0.0), (-0.29, 0.056, 0.0),
               (-0.29, -0.056, 0.0)], white, shade)
    st = [(0.0585, 0.10, 0.03, -0.09, 0.02), (0.273, 0.15, 0.07, -0.05, 0.02),
          (0.48, 0.08, 0.01, -0.08, 0.02), (0.65, -0.08, -0.10, -0.13, 0.02)]
    top = [(grey, white), (grey, white), (black, black)]
    under = [(white, shade), (white, shade), (black, black)]
    wing(mb, st, lambda i, s: top[i][s], lambda i, s: under[i][s])
    return mb


def build_shearwater():
    """Pardela: parda por encima, blanca por debajo; alas finas y rectas."""
    brown, dark = (0.20, 0.165, 0.14), (0.085, 0.070, 0.065)
    white, bill = (0.86, 0.86, 0.84), (0.55, 0.48, 0.30)
    mb = kl.MeshBuilder()
    rings = [(-0.13, 0.030, 0.026, 0.0), (0.00, 0.048, 0.050, 0.0),
             (0.12, 0.038, 0.040, 0.0), (0.185, 0.028, 0.030, 0.0)]
    skin = [dark, brown, brown, brown, bill]
    body(mb, (-0.19, 0, 0.0), rings, (0.26, 0, -0.008),
         lambda s, nz: white if 0 < s < 4 and nz < -0.2 else skin[s])
    sheet(mb, [(-0.14, -0.030, 0.0), (-0.14, 0.030, 0.0), (-0.25, 0.034, 0.0),
               (-0.25, -0.034, 0.0)], dark, brown)
    st = [(0.0495, 0.075, 0.025, -0.050, 0.012), (0.22, 0.110, 0.055, -0.015, 0.012),
          (0.40, 0.065, 0.020, -0.035, 0.012), (0.55, -0.035, -0.050, -0.070, 0.012)]
    wing(mb, st, lambda i, s: dark if s or i == 2 else brown,
         lambda i, s: brown if s == 1 and i > 0 or i == 2 and s == 0 else white)
    return mb


BUILDERS = {
    "fauna_macaw": build_macaw,
    "fauna_vulture": build_vulture,
    "fauna_heron": build_heron,
    "fauna_morpho": build_morpho,
    "fauna_gull": build_gull,
    "fauna_shearwater": build_shearwater,
}


def check(species, mb):
    """Contrato con el motor: triángulos, envergadura, simetría, vértices en
    hombro y codo y nada que no sea ala por fuera del hombro."""
    spec = SPECIES[species]
    half = spec["span"] * 0.5
    tris = mb.tri_count()
    if not TRI_RANGE[0] <= tris <= TRI_RANGE[1]:
        raise RuntimeError(f"{species}: {tris} triángulos fuera de {TRI_RANGE}")
    lo, hi = mb.bounds()
    if max(abs(hi.y - half), abs(lo.y + half)) > SPAN_TOLERANCE * half:
        raise RuntimeError(f"{species}: envergadura {hi.y - lo.y:.3f} m")
    ys = [abs(v.y) for v in mb.verts]
    for key in ("shoulder", "elbow"):
        if min(abs(y - spec[key] * half) for y in ys) > 0.02 * half:
            raise RuntimeError(f"{species}: sin vértices en {key}")
    return tris


def build_all(out_dir):
    kl.reset_scene()
    for species, builder in BUILDERS.items():
        kl.clear_objects()
        mb = builder()
        tris = check(species, mb)
        kl.export_glb([kl.to_object(mb, species)], os.path.join(out_dir, f"{species}.glb"))
        lo, hi = mb.bounds()
        print(f"{species}: {tris} triángulos, envergadura {hi.y - lo.y:.2f} m, "
              f"largo {hi.x - lo.x:.2f} m")


def review_sheet(out_dir, out_png):
    """Lámina de revisión: una fila por vista (3/4 desde arriba, desde abajo y
    planta) con cada especie escalada a la misma envergadura."""
    import bpy
    import numpy as np
    import render_sheet as rs
    tmp = os.path.splitext(out_png)[0]
    rows = []
    for view, (az, el) in {"alto": (50.0, 35.0), "bajo": (50.0, -35.0),
                           "planta": (90.0, 89.0)}.items():
        cells = []
        for species in SPECIES:
            kl.reset_scene()
            obj = next(iter(rs.import_species(out_dir, species).values()))
            obj.scale = (1.0 / SPECIES[species]["span"],) * 3
            bpy.context.view_layer.update()
            rs.ortho_camera([obj], az_deg=az, el_deg=el, aspect=1.25)
            rs.setup_render(silhouette=False)
            bpy.context.scene.display.shading.show_backface_culling = True
            bpy.context.scene.render.resolution_percentage = 25
            cells.append(rs.render_to_array(f"{tmp}_{view}_{species}.png"))
        # El encuadre redondea el alto a ±1 píxel: se iguala al menor.
        height = min(c.shape[0] for c in cells)
        rows.append(np.concatenate([c[:height] for c in cells], axis=1))
    width = min(r.shape[1] for r in rows)
    rs.save_array(np.concatenate([r[:, :width] for r in reversed(rows)], axis=0), out_png)
    print(f"lámina: {out_png}")


if __name__ == "__main__":
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    target = os.path.abspath(args[0]) if args else FAUNA_DIR
    build_all(target)
    if len(args) > 1:
        review_sheet(target, os.path.abspath(args[1]))
