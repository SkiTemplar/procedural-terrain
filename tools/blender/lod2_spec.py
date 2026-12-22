"""Especificación del LOD2 de larga distancia, compartida por el generador
(kit_lod2.py, dentro de Blender) y el verificador (verify_lods.py, Python
normal). No importa bpy ni mathutils: solo tuplas de floats.

El LOD2 es la malla que se dibuja a más de 1 km, donde un árbol ocupa pocos
píxeles: un volumen cerrado muy simple con la misma caja envolvente, el
mismo color medio de copa y, si el LOD0 lo enseña, el tronco visible.
"""

# Presupuesto de triángulos del LOD2 por especie.
TREE_BUDGET = 48
LOD2_BUDGET = {
    "conifer_spruce": TREE_BUDGET,
    "conifer_pine": TREE_BUDGET,
    "broadleaf_oak": TREE_BUDGET,
    "broadleaf_birch": TREE_BUDGET,
    "cactus_saguaro": TREE_BUDGET,
    "palm": TREE_BUDGET,
    "tropical_understory": TREE_BUDGET,
    "tropical_canopy": TREE_BUDGET,
    "tropical_ipe": TREE_BUDGET,
    "tropical_kapok": 64,
    "juniper": 16,
    "shrub_sage": 16,
    "tropical_fern": 16,
    "dead_snag": 16,
    "boulder": 16,
    # El LOD1 de la losa ya tiene 16: el LOD2 baja a 12 para que salga a cuenta.
    "rock_slab": 12,
    "tropical_liana": 48,
    "tropical_strangler": 64,
    "tropical_acai": 48,
    "tropical_walking_palm": 48,
    "tropical_treefern": 48,
    "tropical_heliconia": 16,
    "tropical_aroid": 16,
    "tropical_bamboo": 48,
    "tropical_deadfall": 24,
    "tropical_waterlily": 16,
    "atlantic_windpine": 48,
    "atlantic_beech": 48,
    "atlantic_willow": 48,
    "atlantic_hazel": 32,
    "atlantic_gorse": 16,
    "atlantic_heather": 16,
    "atlantic_bracken": 16,
    "atlantic_marram": 16,
    "atlantic_reed": 16,
    "atlantic_driftwood": 16,
    "atlantic_deadfall": 24,
}

# Especies cuyo color no separa copa y corteza (flor, hierba seca, madera
# muerta): toda la malla cuenta como copa y el LOD2 hereda su color medio.
WHOLE_CROWN = {"tropical_deadfall", "tropical_waterlily", "atlantic_gorse", "atlantic_heather",
               "atlantic_marram", "atlantic_reed", "atlantic_driftwood", "atlantic_deadfall"}

# Tolerancias de la verificación (relativas al LOD0 de la misma variante).
BOUNDS_TOLERANCE = 0.05
COLOR_TOLERANCE = 0.05
# Fracción mínima del área de corteza visible del LOD0 que debe conservar el
# LOD2 (un tronco de 3 caras tiene menos superficie que uno de 6 u 8).
MIN_VISIBLE_WOOD_RATIO = 0.3
# Por debajo de esta área (m²) se considera que el LOD0 no enseña tronco.
MIN_VISIBLE_WOOD_AREA = 1e-4


def is_foliage(rgb):
    """Criterio del motor para distinguir follaje de corteza."""
    r, g, b = rgb[0], rgb[1], rgb[2]
    return g > r and g > b


def is_crown(species, rgb):
    """Copa de la especie. Coincide con el criterio del motor salvo en el
    árbol en flor, cuya copa es amarilla, rosa o lila (el motor la ve como
    no-follaje): ahí la copa es lo que tiene más tono que la corteza gris
    parda (rojo bastante por encima del verde, o azul por encima del verde)."""
    if species in WHOLE_CROWN:
        return True
    if species == "tropical_ipe":
        r, g, b = rgb[0], rgb[1], rgb[2]
        return b > g or (r > 1e-6 and (r - g) / r > 0.15)
    return is_foliage(rgb)


def _sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def tri_area(a, b, c):
    n = _cross(_sub(b, a), _sub(c, a))
    return 0.5 * (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) ** 0.5


def area_below(tri, up, level):
    """Área de la parte del triángulo con coordenada `up` (índice del eje
    vertical) por debajo de `level`: recorte de Sutherland-Hodgman contra un
    plano horizontal."""
    poly = []
    n = len(tri)
    for i in range(n):
        p, q = tri[i], tri[(i + 1) % n]
        p_in, q_in = p[up] < level, q[up] < level
        if p_in:
            poly.append(p)
        if p_in != q_in:
            t = (level - p[up]) / (q[up] - p[up])
            poly.append(tuple(p[k] + (q[k] - p[k]) * t for k in range(3)))
    area = 0.0
    for i in range(1, len(poly) - 1):
        area += tri_area(poly[0], poly[i], poly[i + 1])
    return area


def visible_wood_area(tris, colors, species, up):
    """Área de corteza por debajo de la base de la copa: lo que se ve del
    tronco desde lejos. `tris` es una lista de triángulos (tres tuplas xyz) y
    `colors` el color de cada uno. Sin copa (troncos muertos, rocas) no hay
    nada que la tape y cuenta toda la corteza."""
    crown_lo = None
    for tri, c in zip(tris, colors):
        if is_crown(species, c):
            z = min(p[up] for p in tri)
            crown_lo = z if crown_lo is None else min(crown_lo, z)
    total = 0.0
    for tri, c in zip(tris, colors):
        if is_crown(species, c):
            continue
        total += tri_area(*tri) if crown_lo is None else area_below(tri, up, crown_lo)
    return total
