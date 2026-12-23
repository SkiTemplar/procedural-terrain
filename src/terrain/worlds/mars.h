#pragma once

#include "terrain/generator.h"
#include "terrain/impacts.h"
#include "terrain/rockfall.h"

#include <cstdint>
#include <string>
#include <vector>

// Mundo «marte»: llanura craterizada antigua, un cañón tallado por la
// escorrentía de la época fluvial y, encima de todo, los impactos y las dunas
// posteriores. Compone los motores de la Luna (impacts.h), el cañón (LEM con
// estratos) y las dunas (aeolian.h) en orden geológico.
namespace terrain {

// Historia de impactos del recorte partida por la época fluvial: los
// anteriores caen sobre la corteza antes de que el agua talle el cañón y los
// posteriores sobre el relieve ya tallado. Ordenados del más viejo al más joven.
struct MarsHistory {
    std::vector<impacts::Impact> early;
    std::vector<impacts::Impact> late;
};

// Edad (Ga antes del presente) en que el agua deja de tallar el cañón.
inline constexpr double kMarsFluvialEndGa = 3.5;

[[nodiscard]] impacts::HistoryParams mars_history_params(const TerrainConfig& cfg);
[[nodiscard]] MarsHistory mars_history(const TerrainConfig& cfg);

// Impactos posteriores al cañón sobre el relieve final (data.height) con su
// degradación difusiva, y el albedo del polvo según la edad de exposición de
// cada punto (data.surface_albedo). Va justo tras el LEM, antes de la
// erosión térmica.
// Devuelve los cuencos de brecha (1) para clasificar materiales.
std::vector<std::uint8_t> apply_mars_late_impacts(TerrainData& data, const TerrainConfig& cfg);

// Desprendimientos de las paredes del cañón: los de siempre más la reptación
// del canchal con la misma difusividad que degrada los cráteres.
[[nodiscard]] RockfallParams mars_rockfall_params() noexcept;

// Arena eólica atrapada en las depresiones (fondos de cráter y de cañón) con
// el autómata de las dunas, sobre el relieve ya relajado: rellena
// data.sand_m, suma la arena a data.height y oscurece el albedo donde cubre.
void deposit_mars_sand(TerrainData& data, const TerrainConfig& cfg);

// Medidas del mundo generado para tests y volcados.
struct MarsMetrics {
    float relief_m = 0.0f;          // cota máxima menos mínima
    float wall_frac = 0.0f;         // fracción del área con pendiente > 45°
    float sand_area_frac = 0.0f;    // fracción del área con arena eólica
    float sand_mean_height_m = 0.0f; // cota media de las celdas con arena
    float world_mean_height_m = 0.0f;
};

[[nodiscard]] MarsMetrics measure_mars(const TerrainData& data);

// Informe de una línea por medida para el volcado de verificación.
[[nodiscard]] std::string mars_report(const TerrainData& data);

} // namespace terrain
