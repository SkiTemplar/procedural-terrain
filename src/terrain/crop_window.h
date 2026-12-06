#pragma once

#include "terrain/hydrology.h"
#include "terrain/strata.h"

#include <cstdint>
#include <vector>

namespace terrain {

class Heightfield;

// Paso del dominio simulado (sres², con `margin` celdas por borde) a la
// ventana visible (res², su centro) de los campos que no son un simple
// recorte: el agua que cruza el borde y la serie estratificada.

// Área drenada (m²) que entra en la ventana: la de toda celda exterior cuya
// receptora D8 queda dentro, asignada a la celda de su camino aguas abajo
// que ya está a unas celdas del borde. Grid res².
[[nodiscard]] std::vector<float> window_inflow_m2(const std::vector<float>& drainage_m2,
                                                  const std::vector<std::uint32_t>& receiver,
                                                  int sres, int margin, int res);

// Celdas del borde de la ventana (grid res²) por las que el agua NO sale: su
// receptora D8 en el dominio simulado queda dentro de la ventana.
[[nodiscard]] std::vector<std::uint8_t> window_sealed_border(
    const std::vector<std::uint32_t>& receiver, int sres, int margin, int res);

// Contorno de la hidrología fina a partir de la ventana macro (grid
// macro_res²). El aporte (m²) pasa a unidades de Hydrology::flow (celdas
// finas) y entra por la celda fina más baja de su celda macro: el lecho del
// cauce, no una ladera vecina. Cada muestra del borde fino hereda el sellado
// de su celda macro.
[[nodiscard]] CropBoundary crop_boundary_fine(const std::vector<float>& macro_inflow_m2,
                                              const std::vector<std::uint8_t>& macro_sealed,
                                              int macro_res, const Heightfield& hf);

// Serie del LEM (techo en el marco del relieve inicial, grid simulado) en
// cotas reales del mundo y en la ventana visible: el techo sube con el uplift
// acumulado de su celda y se refiere a la cota `datum` del nivel de base.
[[nodiscard]] Stratigraphy strata_to_world(const Stratigraphy& lem_strata,
                                           const std::vector<float>& uplift,
                                           float uplift_total_m, float datum_m, int sres,
                                           int margin, int res);

} // namespace terrain
