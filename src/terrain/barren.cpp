#include "terrain/barren.h"

#include <algorithm>
#include <cmath>
#include <execution>
#include <limits>
#include <numeric>

namespace terrain {

namespace {

// Espesor mínimo de derrubio que se lee como canchal y pendiente a partir de
// la cual ya es la pared misma (los mismos umbrales que la ecología).
constexpr float kTalusMinM = 0.3f;
constexpr float kTalusMaxTan = 1.0f;
// Espesor de arena eólica desde el que la superficie es arena aunque la cara
// de avalancha supere la pendiente de la roca desnuda.
constexpr float kSandCoverM = 0.25f;

} // namespace

Hydrology dry_hydrology(std::size_t cells) {
    Hydrology h;
    h.water_level.assign(cells, std::numeric_limits<float>::quiet_NaN());
    h.flow.assign(cells, 0.0f);
    h.lake.assign(cells, 0);
    h.whitewater.assign(cells, 0);
    return h;
}

void classify_barren_materials(TerrainData& data, const std::vector<float>& talus_m,
                               const std::vector<std::uint8_t>& breccia) {
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    const size_t cells = static_cast<size_t>(res) * static_cast<size_t>(res);
    data.material.assign(cells, Material::Sand);
    data.forest_density.assign(cells, 0.0f);
    data.max_height_m = *std::max_element(hf.data().begin(), hf.data().end());
    // Sin nieve ni bosque: las líneas de referencia de la paleta quedan por
    // encima de cualquier cota.
    data.snow_line_m = data.max_height_m + 1.0e4f;
    data.treeline_m = data.max_height_m + 1.0e4f;
    const bool has_breccia = breccia.size() == cells;
    const bool has_talus = talus_m.size() == cells;
    const bool has_sand = data.sand_m.size() == cells;

    std::vector<int> rows(static_cast<size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(res)
                           + static_cast<size_t>(x);
            const glm::vec3 n = hf.normal_at(x, z);
            const float tan_slope =
                std::sqrt(std::max(0.0f, 1.0f - n.y * n.y)) / std::max(n.y, 1e-3f);
            Material m = Material::Sand;
            if (has_sand && data.sand_m[i] >= kSandCoverM) {
                data.material[i] = m;
                continue;
            }
            if (has_talus && talus_m[i] >= kTalusMinM && tan_slope < kTalusMaxTan) {
                m = Material::Gravel;
            } else if (tan_slope > (has_breccia && breccia[i] != 0 ? kBrecciaRockTan : kBareRockTan)) {
                m = Material::Rock;
            }
            data.material[i] = m;
        }
    });
}

} // namespace terrain
