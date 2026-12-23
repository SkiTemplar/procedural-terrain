#pragma once

#include "terrain/generator.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// Superficie de los mundos sin agua ni vida (WorldRecipe::has_water y
// has_life a false): no hay red de drenaje, suelo ni vegetación. Lo que queda
// es regolito, la roca que asoma donde la pendiente supera el reposo del
// material suelto y los canchales de los desprendimientos.
namespace terrain {

// Tangente de pendiente a partir de la cual el regolito no se sostiene y
// asoma la roca de la pared (~32°, algo por debajo del reposo del derrubio:
// las paredes relajadas quedan en ese ángulo y pierden su manto suelto).
inline constexpr float kBareRockTan = 0.62f;
// La pared de un cráter joven es brecha que se deslizó hasta su reposo (~33°,
// tan 0,65), más la pendiente del terreno donde cayó: por debajo de esta
// tangente sigue siendo derrubio suelto. Con el umbral de la roca, el material
// cambiaba celda a celda en parches dentados.
inline constexpr float kBrecciaRockTan = 1.0f;

// Hidrología sin agua: sin láminas (NaN), sin caudal, sin lagos.
[[nodiscard]] Hydrology dry_hydrology(std::size_t cells);

// Materiales de un mundo estéril: Sand = regolito, Rock = pared desnuda,
// Gravel = canchal (`talus_m` de rockfall_talus, vacío = sin canchales).
// `breccia` marca los cuencos de los impactos posteriores al relieve
// (vacío = ninguna).
void classify_barren_materials(TerrainData& data, const std::vector<float>& talus_m,
                               const std::vector<std::uint8_t>& breccia = {});

} // namespace terrain
