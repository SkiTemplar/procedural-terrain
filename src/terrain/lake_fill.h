#pragma once

#include <cstdint>
#include <vector>

namespace terrain {

// Manejo de lagos del LEM (grid cuadrado res²): rellena las depresiones con
// una pendiente mínima hacia los desagües para que todo drene.

// Priority-flood + epsilon (Barnes): rellena los pits con pendiente mínima
// hacia el borde. Dentro del bucle LEM es el manejo de lagos: sin él, las
// cuencas endorreicas se inflan en bloque hasta formar mesetas.
// `outlet` (opcional): 1 = celda de desagüe. Vacío = el borde del grid.
void fill_pits(std::vector<float>& h, int res, const std::vector<std::uint8_t>& outlet = {});

// Mismo relleno con la cola FIFO de Barnes et al. (2014, "Priority-Flood",
// alg. 3) para las celdas de depresiones y llanos. El desempate difiere del
// de fill_pits: no lo sustituye en el LEM clásico.
void fill_pits_fifo(std::vector<float>& h, int res, const std::vector<std::uint8_t>& outlet);

} // namespace terrain
