"""Lámina de revisión del kit, renderizada con Workbench en segundo plano.

Uso: blender --background --factory-startup --python tools/blender/render_sheet.py -- \
         <carpeta_modelos> <salida.png> [<salida_variantes.png>]

- <salida.png>: todas las especies (variante 1, LOD0) en fila a escala real
  con una figura humana de 1,8 m; arriba vista ortográfica de 3/4 con color
  por vértice y abajo la silueta frontal en negro.
- <salida_variantes.png>: una celda por especie con las 3 variantes LOD0
  delante y sus LOD1 detrás, cada celda con su propio encuadre y la figura.
"""

import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import bpy  # noqa: E402
import numpy as np  # noqa: E402
from mathutils import Vector  # noqa: E402

import kit_lib as kl  # noqa: E402

ORDER = ["conifer_spruce", "conifer_pine", "broadleaf_oak", "broadleaf_birch",
         "dead_snag", "juniper", "shrub_sage", "cactus_saguaro", "palm",
         "tropical_kapok", "tropical_understory", "boulder", "rock_slab"]
# KIT_ESPECIES="a,b" limita las láminas a esas especies (revisión de una familia).
if os.environ.get("KIT_ESPECIES"):
    ORDER = os.environ["KIT_ESPECIES"].split(",")
BACKGROUND = (0.62, 0.63, 0.65)
WIDTH_PX = 2400


def set_enum(owner, prop, value):
    """Asigna un enum validándolo contra su RNA. Los enums dinámicos (motor,
    transformada de vista) no listan sus valores en el RNA estático: para
    ellos manda el error de la propia asignación."""
    items = [i.identifier for i in owner.bl_rna.properties[prop].enum_items]
    try:
        setattr(owner, prop, value)
    except TypeError as exc:
        raise RuntimeError(f"{prop}={value} no existe; opciones: {items}") from exc


def human_figure():
    """Maniquí de 1,8 m (piernas, torso, brazos y cabeza) en naranja."""
    mb = kl.MeshBuilder()
    orange = (0.9, 0.25, 0.05)
    for sx in (-0.11, 0.11):
        kl.tube(mb, [Vector((sx, 0, 0)), Vector((sx, 0, 0.9))], [0.075, 0.09], 6,
                lambda i, k: orange)
        kl.tube(mb, [Vector((sx * 2.4, 0, 1.45)), Vector((sx * 2.9, 0, 0.82))], [0.055, 0.045],
                6, lambda i, k: orange)
    kl.tube(mb, [Vector((0, 0, 0.85)), Vector((0, 0, 1.52))], [0.17, 0.2], 8,
            lambda i, k: orange, cap_end=True)
    kl.blob(mb, (0, 0, 1.66), (0.11, 0.11, 0.13), orange, Vector((0, 0, 0)), ("ico", 1),
            lump=0.0)
    obj = kl.to_object(mb, "human_1_8m")
    return obj


def import_species(models_dir, species):
    path = os.path.join(models_dir, f"{species}.glb")
    if not os.path.exists(path):
        print(f"AVISO: falta {path}")
        return {}
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    return {o.name: o for o in bpy.data.objects if o not in before and o.type == "MESH"}


def world_bounds(objs):
    pts = [o.matrix_world @ Vector(c) for o in objs for c in o.bound_box]
    lo = Vector((min(p.x for p in pts), min(p.y for p in pts), min(p.z for p in pts)))
    hi = Vector((max(p.x for p in pts), max(p.y for p in pts), max(p.z for p in pts)))
    return lo, hi


def layout_row(objs, gap):
    """Coloca los objetos en fila a lo largo de X, sin solaparse."""
    x = 0.0
    for o in objs:
        bpy.context.view_layer.update()
        lo, hi = world_bounds([o])
        o.location.x += x - lo.x
        x += (hi.x - lo.x) + gap
    bpy.context.view_layer.update()


def ortho_camera(objs, az_deg, el_deg, margin=0.06, aspect=None):
    """Cámara ortográfica que encuadra los objetos desde el acimut/elevación
    dados; ajusta la resolución al encuadre o, con `aspect` (ancho/alto),
    amplía el encuadre hasta esa proporción."""
    scene = bpy.context.scene
    cam_data = bpy.data.cameras.get("sheet_cam") or bpy.data.cameras.new("sheet_cam")
    set_enum(cam_data, "type", "ORTHO")
    cam = bpy.data.objects.get("sheet_cam") or bpy.data.objects.new("sheet_cam", cam_data)
    if cam.name not in scene.collection.objects:
        scene.collection.objects.link(cam)
    az, el = math.radians(az_deg), math.radians(el_deg)
    fwd = Vector((math.sin(az) * math.cos(el), math.cos(az) * math.cos(el), -math.sin(el)))
    right = fwd.cross(Vector((0, 0, 1))).normalized()
    up = right.cross(fwd).normalized()
    pts = [o.matrix_world @ Vector(c) for o in objs for c in o.bound_box]
    xs = [p.dot(right) for p in pts]
    ys = [p.dot(up) for p in pts]
    ds = [p.dot(fwd) for p in pts]
    w = (max(xs) - min(xs)) * (1 + 2 * margin)
    h = (max(ys) - min(ys)) * (1 + 2 * margin)
    if aspect:
        w, h = max(w, h * aspect), max(h, w / aspect)
    center = right * (0.5 * (max(xs) + min(xs))) + up * (0.5 * (max(ys) + min(ys)))
    cam.location = center + fwd * (min(ds) - 50.0)
    cam.rotation_euler = fwd.to_track_quat("-Z", "Y").to_euler()
    cam_data.ortho_scale = max(w, h)
    cam_data.clip_end = (max(ds) - min(ds)) + 200.0
    scene.camera = cam
    scene.render.resolution_x = WIDTH_PX if w >= h else max(64, int(WIDTH_PX * w / h))
    scene.render.resolution_y = max(64, int(WIDTH_PX * h / w)) if w >= h else WIDTH_PX
    set_enum(cam_data, "sensor_fit", "AUTO")


def setup_render(silhouette):
    scene = bpy.context.scene
    set_enum(scene.render, "engine", "BLENDER_WORKBENCH")
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = False
    set_enum(scene.view_settings, "view_transform", "Standard")
    shading = scene.display.shading
    if silhouette:
        set_enum(shading, "light", "FLAT")
        set_enum(shading, "color_type", "SINGLE")
        shading.single_color = (0.0, 0.0, 0.0)
    else:
        set_enum(shading, "light", "STUDIO")
        set_enum(shading, "color_type", "VERTEX")
        shading.show_cavity = False
    shading.show_shadows = not silhouette
    scene.display.shadow_focus = 0.2
    world = bpy.data.worlds.get("sheet") or bpy.data.worlds.new("sheet")
    world.color = (1.0, 1.0, 1.0) if silhouette else BACKGROUND
    scene.world = world


def render_to_array(path):
    scene = bpy.context.scene
    scene.render.filepath = path
    set_enum(scene.render.image_settings, "file_format", "PNG")
    bpy.ops.render.render(write_still=True)
    img = bpy.data.images.load(path, check_existing=False)
    w, h = img.size
    arr = np.array(img.pixels[:], dtype=np.float32).reshape(h, w, 4)
    bpy.data.images.remove(img)
    return arr


def stack_vertical(arrays, width):
    out = []
    for a in arrays:
        h, w, _ = a.shape
        pad = np.ones((h, width, 4), dtype=np.float32)
        pad[:, :w] = a[:, :width]
        out.append(pad)
        out.append(np.ones((8, width, 4), dtype=np.float32) * 0.2)
    # Las filas de píxeles de Blender van de abajo arriba: se apilan al revés.
    return np.concatenate(list(reversed(out[:-1])), axis=0)


def save_array(arr, path):
    h, w, _ = arr.shape
    img = bpy.data.images.new("sheet_out", w, h, alpha=True)
    img.pixels = arr.ravel().tolist()
    img.filepath_raw = path
    img.file_format = "PNG"
    img.save()
    bpy.data.images.remove(img)


def main_sheet(models_dir, out_png):
    kl.reset_scene()
    row = [human_figure()]
    for species in ORDER:
        objs = import_species(models_dir, species)
        for name, o in objs.items():
            if name != f"{species}_v1_lod0":
                bpy.data.objects.remove(o, do_unlink=True)
            else:
                row.append(o)
    layout_row(row, gap=2.5)
    tmp = os.path.splitext(out_png)[0]
    ortho_camera(row, az_deg=35.0, el_deg=14.0)
    setup_render(silhouette=False)
    a = render_to_array(tmp + "_34.png")
    ortho_camera(row, az_deg=0.0, el_deg=0.0)
    setup_render(silhouette=True)
    b = render_to_array(tmp + "_silueta.png")
    save_array(stack_vertical([a, b], max(a.shape[1], b.shape[1])), out_png)
    print(f"lámina: {out_png}")


def variants_sheet(models_dir, out_png):
    cells = []
    tmp_dir = os.path.splitext(out_png)[0] + "_celdas"
    os.makedirs(tmp_dir, exist_ok=True)
    for species in ORDER:
        kl.reset_scene()
        objs = import_species(models_dir, species)
        if not objs:
            continue
        front = [objs[f"{species}_v{v}_lod0"] for v in range(3)]
        back = [objs[f"{species}_v{v}_lod1"] for v in range(3)]
        for o in set(objs.values()) - set(front) - set(back):
            bpy.data.objects.remove(o, do_unlink=True)
        fig = human_figure()
        layout_row([fig] + front, gap=1.0)
        layout_row(back, gap=1.0)
        lo, hi = world_bounds(front)
        for o in back:
            o.location.y += (hi.y - lo.y) + 2.0
        bpy.context.view_layer.update()
        ortho_camera([fig] + front + back, az_deg=25.0, el_deg=12.0, aspect=4.0 / 3.0)
        setup_render(silhouette=False)
        bpy.context.scene.render.resolution_percentage = 33
        cells.append(render_to_array(os.path.join(tmp_dir, f"{species}.png")))
    cols = 4
    cell_w = max(c.shape[1] for c in cells)
    rows = []
    for r in range(0, len(cells), cols):
        chunk = cells[r:r + cols]
        cell_h = max(c.shape[0] for c in chunk)
        row = np.ones((cell_h, cell_w * cols, 4), dtype=np.float32)
        for i, c in enumerate(chunk):
            row[cell_h - c.shape[0]:, i * cell_w:i * cell_w + c.shape[1]] = c
        rows.append(row)
    save_array(np.concatenate(list(reversed(rows)), axis=0), out_png)
    print(f"variantes: {out_png}")


def grid(cells, cols):
    """Compone celdas (arrays de Blender, filas de abajo arriba) en rejilla."""
    cell_w = max(c.shape[1] for c in cells)
    rows = []
    for r in range(0, len(cells), cols):
        chunk = cells[r:r + cols]
        cell_h = max(c.shape[0] for c in chunk)
        row = np.ones((cell_h, cell_w * cols, 4), dtype=np.float32)
        for i, c in enumerate(chunk):
            row[cell_h - c.shape[0]:, i * cell_w:i * cell_w + c.shape[1]] = c
            row[:, i * cell_w:i * cell_w + 3] = 0.2
        rows.append(row)
        rows.append(np.ones((4, cell_w * cols, 4), dtype=np.float32) * 0.2)
    return np.concatenate(list(reversed(rows[:-1])), axis=0)


def lods_sheet(models_dir, out_png, variant=1):
    """Una celda por especie con LOD0, LOD1 y LOD2 de la misma variante de
    izquierda a derecha, con color por vértice; debajo, sus siluetas."""
    cells = []
    tmp_dir = os.path.splitext(out_png)[0] + "_celdas"
    os.makedirs(tmp_dir, exist_ok=True)
    for species in ORDER if os.environ.get("KIT_ESPECIES") else kl.SPECIES:
        kl.reset_scene()
        objs = import_species(models_dir, species)
        names = [f"{species}_v{variant}_lod{lod}" for lod in range(kl.LODS)]
        if not all(n in objs for n in names):
            print(f"AVISO: {species} sin los {kl.LODS} LOD")
            continue
        row = [objs[n] for n in names]
        for o in set(objs.values()) - set(row):
            bpy.data.objects.remove(o, do_unlink=True)
        lo, hi = world_bounds(row[:1])
        layout_row(row, gap=0.25 * (hi.x - lo.x) + 0.3)
        ortho_camera(row, az_deg=30.0, el_deg=12.0, aspect=2.0)
        setup_render(silhouette=False)
        bpy.context.scene.render.resolution_percentage = 30
        color = render_to_array(os.path.join(tmp_dir, f"{species}.png"))
        ortho_camera(row, az_deg=0.0, el_deg=0.0, aspect=4.0)
        setup_render(silhouette=True)
        bpy.context.scene.render.resolution_percentage = 30
        sil = render_to_array(os.path.join(tmp_dir, f"{species}_silueta.png"))
        cells.append(stack_vertical([color, sil], max(color.shape[1], sil.shape[1])))
    save_array(grid(cells, 4), out_png)
    print(f"LOD: {out_png}")


if __name__ == "__main__":
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    if len(args) == 3 and args[0] == "--lods":
        lods_sheet(os.path.abspath(args[1]), os.path.abspath(args[2]))
        sys.exit(0)
    if len(args) < 2:
        raise SystemExit("uso: render_sheet.py -- <modelos> <lamina.png> [<variantes.png>]\n"
                         "     render_sheet.py -- --lods <modelos> <lods.png>")
    main_sheet(os.path.abspath(args[0]), os.path.abspath(args[1]))
    if len(args) > 2:
        variants_sheet(os.path.abspath(args[0]), os.path.abspath(args[2]))
