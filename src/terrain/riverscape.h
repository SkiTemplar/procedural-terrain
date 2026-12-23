#pragma once

#include "terrain/heightfield.h"
#include "terrain/hydrology.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace terrain {

// Sentinela del grafo D8: celda sin receptora (borde del mapa).
inline constexpr std::size_t kNoDownstream = std::numeric_limits<std::size_t>::max();

// ---- Agua v2 (pasos sobre la red de drenaje ya calculada) ----
// Operan sobre el grafo D8 (`downstream`) y el orden de proceso por altura
// rellenada descendente (`order`) que construye compute_hydrology.

// Efluentes de lagos: cada lago superviviente desagua por su saddle (la
// receptora exterior con más caudal). El río que sale hereda el caudal del
// lago — se le garantiza rango de río (floor sobre `flow`) y nacimiento
// maduro (`from_lake`), y el labio se rompe con una muesca de 1-2 celdas de
// pendiente monótona para que la lámina salga visiblemente de la cubeta.
void connect_lake_effluents(Heightfield& hf, Hydrology& out,
                            const std::vector<std::size_t>& downstream,
                            float river_threshold, float sea_level,
                            std::vector<std::uint8_t>& from_lake);

// Perfil longitudinal monótono: el lecho de un río nunca sube aguas abajo.
// Los bultos residuales (amplificación, tallado) embalsaban la lámina y
// cortaban el cauce en escalones. Solo talla, nunca eleva; respeta lagos.
// Desde `trunk_flow` celdas de caudal (río alóctono) la caída mínima por celda
// es casi nula: su pendiente natural es menor que la de un arroyo.
void enforce_monotone_beds(Heightfield& hf, const Hydrology& out,
                           const std::vector<std::size_t>& order,
                           const std::vector<std::size_t>& downstream,
                           float river_threshold, float sea_level, float trunk_flow);

// Cascadas y rápidos (Peytavie 2019): sobre el perfil z(s) suavizado de cada
// río, los tramos con pendiente de knickpoint se colapsan en rellano + pared
// vertical + plunge pool (saltos grandes se parten en varios pisos); los
// tramos de rápido reciben micro-escalones y flag whitewater para el render.
// `channel_width_m`: anchura de cauce lleno por celda (hydraulic_geometry.h).
void carve_cascades(Heightfield& hf, Hydrology& out,
                    const std::vector<std::size_t>& order,
                    const std::vector<std::size_t>& downstream,
                    float river_threshold, std::span<const float> channel_width_m,
                    float sea_level);

// Parámetros compartidos por los pases de Agua v2 posteriores al tallado.
struct RiverscapeParams {
    float threshold;     // caudal mínimo de río (celdas equivalentes)
    // Anchura de cauce lleno por celda en metros, de su caudal absoluto
    // (hydraulic_geometry.h); 0 fuera de los ríos.
    std::span<const float> channel_width_m;
    float sea_level;
    std::uint32_t seed;  // determinismo de deltas e islotes
    // Caudal desde el que el cauce es el del río alóctono encajado, que no
    // lleva barras: la sección va llena de pared a pared, con más calado del
    // que levanta un islote. Infinito sin él.
    float trunk_flow = std::numeric_limits<float>::infinity();
};

// Confluencias limpias: en cada unión de ríos maduros, poza de socavación
// (scour) con cama al mínimo de ambos cauces y fillet del esquinazo interior
// (espigón de grava redondeado en vez de cuña vertical de hierba).
void smooth_confluences(Heightfield& hf, Hydrology& out,
                        const std::vector<std::size_t>& order,
                        const std::vector<std::size_t>& downstream,
                        const RiverscapeParams& p);

// Deltas: en las bocas de caudal alto sobre costa tendida, lóbulo de
// deposición a ras de mar surcado por distributarios que se bifurcan
// recursivamente (brazos 100-220 m, w_hijo = w_padre/√2, 60-75° entre
// hermanos). Las islas interdistributarias emergen solas del lóbulo.
void build_deltas(Heightfield& hf, Hydrology& out,
                  const std::vector<std::size_t>& order,
                  const std::vector<std::size_t>& downstream,
                  const RiverscapeParams& p);

// Islotes fluviales: barras alargadas alineadas al flujo en los tramos
// anchos y tendidos (elipse gaussiana con pico sobre la lámina, cauce
// ensanchado alrededor para que el agua siga pasando).
void stamp_channel_bars(Heightfield& hf, Hydrology& out,
                        const std::vector<std::size_t>& order,
                        const std::vector<std::size_t>& downstream,
                        const RiverscapeParams& p);

} // namespace terrain
