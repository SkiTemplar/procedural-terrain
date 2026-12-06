#pragma once

#include "terrain/generator.h"

#include <cstddef>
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

// Hidrología sin agua: sin láminas (NaN), sin caudal, sin lagos.
[[nodiscard]] Hydrology dry_hydrology(std::size_t cells);

// Materiales de un mundo estéril: Sand = regolito, Rock = pared desnuda,
// Gravel = canchal (`talus_m` de rockfall_talus, vacío = sin canchales).
void classify_barren_materials(TerrainData& data, const std::vector<float>& talus_m);

} // namespace terrain
