#pragma once

#include "terrain/aeolian.h"
#include "terrain/generator.h"
#include "terrain/noise.h"

#include <string>
#include <vector>

namespace terrain {

// Mundo «dunas» (erg): el LEM talla un sustrato rocoso de poco relieve y el
// autómata eólico (aeolian.h) reparte sobre él la arena disponible.

// Relieve del erg: sustrato tallado por el LEM con uplift débil sobre un
// grid de ~50 m (una llanura no necesita más) y arena repartida por el
// autómata de Werner sobre un grid periódico de ~10 m; amplificación a la
// resolución fina con el borde de cresta reconstruido y la avalancha
// reaplicada a esa resolución. Rellena data.height, data.sand_m, la
// litología del sustrato y el viento resultante.
void build_erg_relief(TerrainData& data, const Noise& noise, const TerrainConfig& cfg);

// Arena eólica sobre un relieve ya tallado (otro mundo con campos de dunas
// locales): el autómata reparte la arena inicial initial_sand_m sobre el
// sustrato ed (ambos res² del heightfield, cota real y espesor en m) con el
// régimen de viento de cfg y devuelve el espesor final amplificado a esa
// celda, con el borde de cresta reconstruido y la avalancha al reposo.
[[nodiscard]] std::vector<float> settle_sand_on_relief(const TerrainConfig& cfg,
                                                       const std::vector<float>& bed,
                                                       const std::vector<float>& initial_sand_m);

// Materiales del erg: arena donde el motor dejó arena; donde aflora el
// sustrato, pavimento de grava (reg) o roca en los resaltes empinados.
void classify_erg_materials(TerrainData& data);

// Régimen de viento del preset en el formato del autómata (dirección HACIA
// la que sopla cada modo y su fracción de tiempo).
[[nodiscard]] std::vector<aeolian::WindMode> erg_wind_modes(const TerrainConfig& cfg);

// Métricas de forma del erg generado, medidas sobre el relieve final
// remuestreado a ~10 m.
[[nodiscard]] aeolian::ErgMetrics measure_erg_world(const TerrainData& data);

// Informe de una línea por métrica para el volcado de verificación.
[[nodiscard]] std::string erg_report(const TerrainData& data);

} // namespace terrain
