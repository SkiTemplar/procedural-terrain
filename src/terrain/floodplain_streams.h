#pragma once

// Arroyos de la llanura aluvial. La red de drenaje D8 solo conoce ocho
// direcciones: sobre un llano sus rutas son rectas de la rejilla. Un arroyo de
// llanura migra con la misma ley que el río grande (terrain/meander.h), a la
// escala de su anchura: cada tramo de la red parte de su ruta de drenaje,
// migra con la orilla más resistente cuanto más alta sobre su cauce (el fondo
// de su valle lo confina) y talla su lecho en el relieve. La hidrología
// posterior encuentra el cauce hecho y lo sigue.

#include "terrain/floodplain.h"

#include <cstdint>
#include <vector>

namespace terrain::floodplain {

// Red de drenaje de partida (campos de la rejilla).
struct DrainageView {
    const std::vector<std::uint32_t>& receiver;
    const std::vector<float>& area_m2;
    const std::vector<float>& filled_m;  // cota con las depresiones llenas
};

struct StreamParams {
    float min_area_m2 = 4.0e5f;        // cuenca a partir de la que hay arroyo
    float river_half_width_m = 60.0f;  // cauce del río: los arroyos acaban en él
    // Anchura mínima en celdas: la rejilla no resuelve meandros más finos.
    float min_width_cells = 1.2f;
    float duration_yr = 2000.0f;
    float dt_yr = 2.0f;
    // Tasa de migración en anchuras al año por unidad de curvatura W·C: la
    // del río, que a su escala vale para cualquier cauce aluvial.
    float migration_widths_yr = 0.05f;
};

// Relieve con los arroyos de la red tallados. `river_axis` es el eje del río.
[[nodiscard]] std::vector<float> carve_streams(const Grid& grid, const std::vector<float>& z,
                                               const DrainageView& drainage,
                                               const std::vector<glm::vec2>& river_axis,
                                               const StreamParams& p,
                                               const Heterogeneity& heterogeneity,
                                               const meander::BankDisturbance& disturbance);

} // namespace terrain::floodplain
