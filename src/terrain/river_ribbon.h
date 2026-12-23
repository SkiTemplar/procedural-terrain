#pragma once

#include "terrain/generator.h"

#include <vector>

namespace terrain {

// CINTA DE LOS RÍOS (T3), sin OpenGL. El cauce se talla con discos a lo largo
// del camino D8, que avanza en pasos de celda ortogonales y diagonales: la
// lámina que lo llena dibujaba el zigzag de la rejilla. Aquí el eje de cada
// río se suaviza a lo largo de su propio trazado (difusión laplaciana sobre
// la cadena receptora/donante principal, con el desplazamiento acotado a
// kRibbonMaxShift celdas para no salirse del cauce tallado) y cada muestra de
// la lámina recibe su desvío lateral con signo respecto a ese eje y el
// semiancho de la lámina. El shader solo pinta agua a menos de un semiancho
// del eje: la orilla sigue la curva suave, no los escalones de celda. El
// relieve tallado no cambia (el hash golden tampoco).
//
// Semiancho: la geometría hidráulica de cauce lleno (hydraulic_geometry.h)
// fija la anchura del cauce; a caudal ordinario la lámina ocupa una fracción
// de ella (Leopold y Maddock 1953, en sección w ∝ Q^0.26: con Q_m = Q_bf/15,
// w ≈ 0.5·w_bf). Se toma kRibbonFillFrac de la anchura de cauce lleno, con
// un mínimo visible y sin pasar del semiancho tallado.
inline constexpr int kRibbonSmoothPasses = 10;
inline constexpr float kRibbonMaxShift = 0.9f;     // celdas
inline constexpr float kRibbonFillFrac = 0.62f;    // de la anchura de cauce lleno
inline constexpr float kRibbonMinHalfM = 0.9f;
inline constexpr int kRibbonSearchCells = 2;       // tramos de eje alrededor del nodo
// El cauce de un río alóctono (hydrology.h, kTrunkFlowFrac) no lleva cinta: el
// agua ocupa la sección entera. Desnivel sobre la lámina del eje hasta el que
// una celda es de la sección y no de un afluente que baja a ella.
inline constexpr float kTrunkSectionRiseM = 0.5f;

struct RiverRibbon {
    // Por muestra del heightfield. half_width_m: > 0 cinta de río con su
    // semiancho; 0 = lámina sin cinta (lago, remanso, río alóctono, charca
    // suelta: se pinta entera). lateral_m: desvío con signo respecto al eje suavizado
    // (positivo a la izquierda de la corriente).
    std::vector<float> lateral_m;
    std::vector<float> half_width_m;
};

[[nodiscard]] RiverRibbon compute_river_ribbon(const TerrainData& data);

} // namespace terrain
