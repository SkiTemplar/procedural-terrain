#pragma once

#include "terrain/lem.h"
#include "terrain/noise.h"
#include "terrain/terrain_config.h"

#include <glm/glm.hpp>

#include <vector>

namespace terrain {

// Campos de entrada del LEM en el grid macro. `res` es el lado del grid
// SIMULADO; con `margin` > 0 lleva ese número de celdas de margen por borde
// alrededor del dominio visible (recorte de tierra firme: el nivel de base
// queda fuera) y los campos se recortan al centro tras el LEM.
struct MacroPriors {
    int res = 0;
    int margin = 0;
    std::vector<float> uplift;
    std::vector<float> lithology;
    std::vector<float> seabed;  // vacío = LEM clásico (nivel de base a cota 0)
    std::vector<float> cliff;   // acantilado de costa, ya en el grid visible
    // Procesos opcionales del LEM propios del mundo (estratos, aporte
    // exterior, concavidad), en el grid simulado.
    LemOptions lem;
    // Relieve macro ya simulado por el motor propio del mundo (m sobre el
    // nivel de base, mismo grid `res`² con margen). Si no está vacío, el
    // generador no corre el LEM de estado estacionario: el mundo trae su
    // relieve, su edad de superficie (años) y su balance de erosión.
    std::vector<float> relief;
    std::vector<float> surface_age_yr;
    std::vector<float> ground_heat_c;  // calor del suelo (TerrainData::ground_heat_c)
    LemStats relief_stats;
};

// Lo que recibe el constructor de priors de un tipo de mundo.
struct PriorsContext {
    const Noise& noise;
    const TerrainConfig& cfg;
    int macro_res = 0;       // lado del grid macro VISIBLE
    float macro_cell = 0.0f; // metros por celda macro
    glm::vec2 axis{1.0f, 0.0f}; // rumbo tectónico (unitario)
    float margin_frac = 0.0f;   // WorldRecipe::sim_margin
    glm::vec2 wind{0.0f, 0.0f}; // hacia dónde sopla el viento dominante (unitario)
};

// Herramientas compartidas por los priors de todos los mundos (definidas en
// generator.cpp). Cada mundo compone las suyas en src/terrain/worlds/.
namespace priors {

// Litología (0 = roca dura … 1 = blanda) por bandas a lo largo del rumbo
// tectónico más fracturación isótropa.
[[nodiscard]] float lithology(const Noise& noise, glm::vec2 axis, const glm::vec3& p_km);
// Relieve tectónico relativo (crestas alargadas sobre el eje, sin normalizar).
[[nodiscard]] float tectonic_relief(const Noise& noise, glm::vec2 axis, glm::vec3 p_km);
// Divide por el percentil `q` y satura a 1.
void normalize_to_percentile(std::vector<float>& field, float q);
// Recorte de cordillera interior: frente de montaña a los dos lados del eje,
// nivel de base en los antepaíses, margen simulado.
[[nodiscard]] MacroPriors inland(const PriorsContext& ctx);

} // namespace priors

// Priors de cada mundo de recorte (src/terrain/worlds/<mundo>.cpp).
[[nodiscard]] MacroPriors canyon_priors(const PriorsContext& ctx);
[[nodiscard]] MacroPriors dunes_priors(const PriorsContext& ctx);
[[nodiscard]] MacroPriors moon_priors(const PriorsContext& ctx);
[[nodiscard]] MacroPriors volcano_priors(const PriorsContext& ctx);
[[nodiscard]] MacroPriors mars_priors(const PriorsContext& ctx);
[[nodiscard]] MacroPriors jungle_priors(const PriorsContext& ctx);
[[nodiscard]] MacroPriors fjord_priors(const PriorsContext& ctx);

} // namespace terrain
