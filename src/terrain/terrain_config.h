#pragma once

#include <cstdint>

namespace terrain {

// Tipo de mundo: elige la RECETA de procesos (contorno, clima de partida y
// motores de relieve) con la que el pipeline único genera el dominio. La
// receta vive en terrain/world_recipe.h; aquí solo la etiqueta.
enum class WorldKind : std::uint8_t {
    Island,        // isla oceánica: mar en los cuatro bordes (mundo original)
    MountainRange, // recorte de cordillera interior: sin mar, bordes abiertos
    Canyon, // cañón, mesas y badlands: estratos horizontales y río exógeno
    Dunes, // mar de arena: dunas por transporte eólico
    Moon, // superficie lunar: cráteres de impacto, sin agua ni aire
    Volcano, // edificio volcánico: cono, coladas y caldera
    Mars, // Marte: cráteres degradados, cañones y dunas
    Jungle, // llanura tropical: río con meandros, humedal y selva
    Fjord, // costa glaciar: valles en U inundados por el mar
};

// Parámetros del pipeline de generación. Pocos y con significado físico;
// todos tuneables desde el panel de ImGui.
struct TerrainConfig {
    std::uint32_t seed = 20260711; // reinicio de semilla (feedback 2026-07-10)

    WorldKind world = WorldKind::Island;
    // Cota real (m sobre el mar) del nivel de base del recorte en los mundos
    // sin océano: los ríos salen del dominio hacia un nivel de base situado
    // fuera, a esta altitud. Las alturas del mundo son altitudes reales, así
    // que la temperatura (gradiente con la cota) no necesita otro dato. En la
    // isla no se usa: su nivel de base es el mar.
    float base_altitude_m = 0.0f;

    // Dominio: 10×10 km con celda ~2,4 m (generación ~2 min en Debug,
    // asíncrona: la ventana abre al instante con overlay de progreso).
    float size_m = 10000.0f;
    int resolution = 4096;
    float sea_level = 0.0f;
    float sea_depth = 70.0f; // profundidad del fondo lejos de la costa

    // Continentalidad (N2, costa emergente): ya NO es la forma de la isla —
    // es el PRIOR DÉBIL de uplift (dónde puede haber tierra). La costa real
    // es el contorno h=0 del relieve que el LEM erosiona sobre un fondo
    // marino simulado; island_radius escala el prior, no el radio de un disco.
    float island_radius = 0.55f; // fracción del semiancho donde decae el prior
    float coast_warp_m = 700.0f; // distorsión del prior (bahías/penínsulas)
    // Transgresión marina (mecanismo real de las rías): el mar sube unos
    // metros sobre el nivel de base al que gradó la red fluvial del LEM y
    // AHOGA los valles bajos — bahías donde había valles, cabos en las
    // divisorias. 0 = costa exactamente en el nivel de base (sin rías).
    float coast_flood_m = 6.0f;

    // Relieve: el LEM (uplift + stream power) genera la forma; mountain_height
    // es el objetivo de cumbre que calibra su ley de pendientes. base_height
    // es la amplitud de las colinillas de pradera (antes un 24 hardcodeado).
    float base_height_m = 24.0f;
    float mountain_height_m = 1400.0f;

    // Erosión hidráulica (gotas): con el LEM ya no esculpe la forma, solo
    // texturiza laderas y conos de deyección.
    int erosion_droplets = 400000;
    float erosion_strength = 0.30f; // erode rate
    float erosion_deposit = 0.30f;  // deposit rate
    float erosion_inertia = 0.10f;

    // Resistencia de la roca: pendiente crítica de la formación MEDIA (tan;
    // la dura aguanta ×1.2 ≈ 50°, la blanda ×0.84 ≈ 40°). Por encima, la
    // térmica de 8 vecinos la relaja (hasta estabilidad, como mucho
    // thermal_iterations pasadas) y los desprendimientos (rockfall.h) la
    // descargan en canchales al pie. Debe quedar POR ENCIMA de la pendiente
    // de cabecera del LEM (~42°): si no, desmocha los paredones tipo
    // Matterhorn. El derrubio suelto solo aguanta su reposo (33-37°).
    int thermal_iterations = 12;
    float talus_slope = 1.00f; // tan crítica de la roca media (45°)

    // Costa: comprime las alturas bajas → playas anchas y planas. 25 m:
    // con 40 la rampa arena→hierba se veía como un degradado artificial.
    float coast_flatten_band_m = 25.0f;
    float coast_flatten_strength = 0.85f; // playas bien planas

    // Hidrología: pocos ríos pero grandes. El umbral está expresado en celdas
    // equivalentes de un mapa de 1024 (se normaliza por resolución real).
    // Subido 1200 -> 2000 (feedback 2026-07-08): menos riachuelos y que nazcan
    // más abajo (con más cuenca acumulada), no un río brotando en la cima.
    float river_flow_threshold = 2000.0f;
    // La anchura y el calado de los cauces ya no son parámetros: salen del
    // caudal absoluto de cada tramo (terrain/hydraulic_geometry.h). Los
    // presets viejos con river_max_width_m / river_max_depth_m siguen
    // cargando: el lector ignora los campos que no conoce.

    // Erosión fluvial (stream power law, Braun & Willett 2013): talla el
    // perfil longitudinal de la red de drenaje → valles en V y cañones donde
    // coinciden caudal y pendiente, perfiles cóncavos sin caídas verticales.
    // UNA pasada: con varias, el esquema implícito re-propaga el nivel del
    // mar aguas arriba y convierte el río principal en un tajo a cota cero.
    float fluvial_strength = 0.5f;
    int fluvial_iterations = 1;

    // Detalle geométrico fino (solo malla cercana + suelo al caminar). Bajado
    // 1.0 -> 0.55 (feedback 2026-07-08: "picos de vértice no realistas en la
    // superficie"): a plena amplitud, en roca (rough 1.5) el término fino/grano
    // levantaba puntas de casi 2 m sobre celdas de 0.3 m del LOD cercano.
    float detail_amplitude_m = 0.55f;

    // Clima (ecología física). `snow_line_m`: cota de la nieve estacional de
    // la escena con precipitación media y exposición neutra (calibra la fecha
    // de la escena; la línea real sube en solana y sotavento y baja en umbría
    // y barlovento). Ya no es relativa a la cumbre (antes min(valor,
    // 0.60·cumbre)). 875 m deja en el mundo canónico (seed 20260711) un 6-7 %
    // de nieve, como la línea efectiva antigua (min(950, 0.6·1090) = 654 m).
    float snow_line_m = 875.0f;
    // Cota de la isoterma de 10 °C del mes cálido en una ladera neutra: fija
    // la temperatura a nivel del mar con el gradiente de 6.5 °C/km. 500 m es
    // una isla hiperoceánica de veranos frescos (Hébridas, Feroe: límite del
    // bosque natural a 300-500 m); el límite real varía alrededor con la
    // radiación, la exposición al viento y la lluvia.
    float treeline_m = 500.0f;
    // Precipitación anual media en tierra que representa la lluvia relativa 1
    // (2000 mm: fachada atlántica hiperoceánica) y diferencia entre el mes
    // cálido y el frío (8 K: Feroe, Hébridas; 25-30 K en clima continental).
    float mean_precip_mm = 2000.0f;
    float annual_range_c = 8.0f;
    // Castigo del viento dominante sobre el arbolado (0-1). 1 = fachada
    // hiperoceánica barrida por temporales, donde el árbol se refugia de la
    // exposición; ~0.1 = calmas ecuatoriales o interior continental abrigado,
    // donde el bosque cubre también la llanura abierta.
    float wind_stress = 1.0f;
    float rock_slope = 0.85f; // tanβ crítica de retención de suelo (~40°)
    float beach_band_m = 12.0f; // la arena cubre la mayor parte de la zona plana

    // Costa expuesta (Agua v2 paso 8): rosa de vientos del oleaje REI/fetch.
    // wind_dir_deg = DE dónde sopla el dominante (meteorológico); wind_focus
    // 0 = mar isótropo, 1 = todo el oleaje viene del viento dominante.
    float wind_dir_deg = 315.0f;
    float wind_focus = 0.6f;
    float shore_width_scale = 1.0f; // escala global de anchura de orillas

    // Mundo de dunas (motor eólico): segundo modo del régimen de viento (DE
    // dónde sopla, como wind_dir_deg) con su fracción de tiempo relativa al
    // dominante (0 = régimen unimodal), y espesor medio de arena disponible
    // sobre el sustrato.
    float wind2_dir_deg = 45.0f;
    float wind2_weight = 0.0f;
    float sand_supply_m = 15.0f;
};

} // namespace terrain
