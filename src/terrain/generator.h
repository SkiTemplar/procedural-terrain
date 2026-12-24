#pragma once

#include "terrain/biome.h"
#include "terrain/heightfield.h"
#include "terrain/hydrology.h"
#include "terrain/lem.h"
#include "terrain/rockfall.h"
#include "terrain/terrain_config.h"

#include <cstdint>
#include <functional>
#include <vector>

namespace terrain {

enum class Material : std::uint8_t {
    Seabed,
    Sand,
    Grass,
    Forest,
    Rock,
    Snow,
    RiverBed,
    LakeBed,
    Gravel, // orilla expuesta al oleaje con pendiente: playa de grava/cantos
    Marsh,  // orilla abrigada con aporte fluvial: marisma
};

// Sol canónico de generación: la luz horneada y la ecología (solana/umbría)
// usan el azimut y la altura por defecto del panel (ui::DebugState). Mantener
// en sincronía con el default del panel si se cambia.
inline constexpr float kSunAzimuthDeg = 135.0f;
inline constexpr float kSunAltitudeDeg = 30.0f;

// Nº de valores del enum — para histogramas indexados por material.
inline constexpr std::size_t kMaterialCount =
    static_cast<std::size_t>(Material::Marsh) + 1;

struct TerrainData {
    Heightfield height{2, 1.0f};
    Hydrology hydrology;
    std::vector<Material> material;      // por muestra del heightfield
    std::vector<float> forest_density;   // [0,1] gradiente de bosque
    // Bioma por muestra (terrain/biome.h): clasificación de Whittaker del
    // clima simulado. Vacío en los mundos sin vida.
    std::vector<Biome> biome;
    std::vector<float> climate;          // [0,1] 0=frío (Escocia) 1=cálido (Caribe)
    std::vector<float> wave_energy;      // [0,1] REI/fetch en la banda litoral
    // Litología del LEM (grid macro litho_res², bandas 0=dura … 1=blanda):
    // la paleta ancla en ella el matiz de formación de la roca — el color
    // sigue la MISMA geología que el LEM disecciona, no un ruido aparte.
    std::vector<float> lithology;
    int litho_res = 0;
    // Serie estratificada del LEM (vacía en los mundos sin estratos), con el
    // techo en cotas reales del mundo sobre el grid litho_res²: la formación
    // de una celda es la capa a su cota. La usan la resistencia de la roca y
    // la paleta, así que el color sigue a las MISMAS capas que talló el LEM.
    Stratigraphy strata;
    // Área drenada exterior (m²) que entra en el recorte, en la celda de su
    // cauce a unas celdas del borde (grid litho_res²; vacío = ninguna). No
    // va a la caché: solo la usan la hidrología y los tests.
    std::vector<float> inflow_m2;
    // Celdas del borde del recorte (grid litho_res²) por las que el agua no
    // sale: en el dominio simulado su cauce va hacia dentro. Ídem.
    std::vector<std::uint8_t> border_sealed;
    // Lámina (cota del mundo) de los lagos del dominio simulado que corta el
    // borde del recorte (grid litho_res², CropBoundary::kNoPool donde no hay;
    // vacío = ninguno). Ídem.
    std::vector<float> border_pool;
    // Acantilado de costa (grid macro litho_res², 0 = costa suave … 1 =
    // frente acantilado): exposición al oleaje (fetch con la rosa de vientos
    // sobre el prior de continentalidad) × resistencia litológica. Decide
    // dónde el uplift aguanta hasta el mar y ancla el aplanado de costa y la
    // anchura de orilla — sustituye al antiguo sector de ruido y al banding
    // por clima (N2, ranks 2 y 19).
    std::vector<float> coast_cliff;
    // Edad de la superficie (años desde que se formó: colada, piroclasto o
    // derrubio) en el grid macro litho_res². Solo la tienen los mundos que
    // la simulan (volcán); vacío = superficie antigua en todo el dominio.
    std::vector<float> surface_age_yr;
    // Calor que sube del subsuelo (fumarolas), en °C de aire que fundirían la
    // misma nieve; grid macro litho_res². Vacío = suelo frío en todo el dominio.
    std::vector<float> ground_heat_c;
    // Cotas reales del mundo generado — anclas de la paleta (los gradientes
    // de color se normalizan contra ellas, nunca contra cotas absolutas).
    float max_height_m = 0.0f;  // cumbre tras erosión
    float snow_line_m = 0.0f;   // nieve estacional de referencia (cfg.snow_line_m)
    float treeline_m = 0.0f;    // isoterma de 10 °C de referencia (cfg.treeline_m)
    // Iluminación precomputada (sol fijo, decisión Rodrigo 2026-07-09). Grid
    // propio de resolución `light_res` (<= height res): sombra arrojada y AO de
    // cielo son de baja frecuencia y se muestrean bilinealmente por vértice.
    std::vector<float> shadow;           // [0,1] luz directa del sol (1=al sol)
    std::vector<float> sky_ao;           // [0,1] visibilidad de cielo (1=abierto)
    LemStats lem_stats;                  // balance de sedimento del LEM (dump)
    RockfallStats rockfall_stats;        // desprendimientos y canchales (dump)
    int light_res = 0;
    // Dirección HACIA la que sopla el viento dominante de la lluvia
    // orográfica (unitaria; {0,0} = sin viento). Define barlovento/sotavento.
    glm::vec2 wind{0.0f, 0.0f};
    // Precipitación relativa (media 1 en tierra) sobre el relieve final, grid
    // propio precip_res² (<= 1024): advección de humedad con escalas físicas
    // de lavado y ascenso (ecology.h). Alimenta bosque, nieve y sequedad.
    std::vector<float> precipitation;
    int precip_res = 0;
    // Déficit hídrico del suelo [0,1] en el mismo grid que la precipitación
    // (1 − ET/PET del balance de Budyko con la recarga lateral del TWI):
    // agostado de la hierba en la paleta.
    std::vector<float> dryness;
    // Albedo normal del regolito en los mundos sin atmósfera (grid
    // albedo_res²): composición (tierras altas o basalto de mar) y madurez
    // por la edad de exposición que deja la historia de impactos. Vacío en
    // los mundos con vida.
    std::vector<float> surface_albedo;
    int albedo_res = 0;
    // Espesor de arena eólica (m) por muestra del heightfield: lo que el
    // motor de dunas depositó sobre el sustrato. Vacío sin motor eólico.
    std::vector<float> sand_m;
    TerrainConfig config;
};

// Pipeline completo: continentalidad → relieve → erosión → hidrología → materiales.
// `progress` (opcional) se invoca al entrar en cada fase con un literal
// estático — pensado para informar a la UI desde un hilo de trabajo.
TerrainData generate(const TerrainConfig& cfg,
                     const std::function<void(const char*)>& progress = {});

} // namespace terrain
