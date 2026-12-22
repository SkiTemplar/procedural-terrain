#include "fauna/habitat.h"

#include "terrain/world_recipe.h"

#include <algorithm>
#include <cmath>

namespace fauna {

namespace {

constexpr float kTargetCellM = 10.0f;
// Densidad de bosque desde la que una muestra cuenta como arbolada para la
// altura libre: conservador, basta un árbol suelto.
constexpr float kForestPresence = 0.02f;
// Fracción de agua desde la que la celda es lámina navegable a baja altura.
constexpr float kWaterCellFrac = 0.5f;

float field_or(const std::vector<float>& field, std::size_t i, float fallback) {
    return i < field.size() ? field[i] : fallback;
}

// Acumula las muestras del heightfield [x0, x1) × [z0, z1) en una celda.
HabitatCell reduce_block(const terrain::TerrainData& d, bool has_ocean, int x0, int x1, int z0,
                         int z1) {
    HabitatCell c;
    c.floor_m = c.top_m = -1.0e9f;
    const int res = d.height.resolution();
    int fresh = 0;
    float forest = 0.0f;
    float depth = 0.0f;
    for (int z = z0; z < z1; ++z) {
        for (int x = x0; x < x1; ++x) {
            const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                                + static_cast<std::size_t>(x);
            const float ground = d.height.at(x, z);
            const float water = field_or(d.hydrology.water_level, i, NAN);
            const bool is_sea = has_ocean && ground < d.config.sea_level;
            float surface = is_sea ? d.config.sea_level : ground;
            if (!std::isnan(water)) {
                surface = std::max(surface, water);
                fresh += is_sea ? 0 : 1;
            }
            const float trees = field_or(d.forest_density, i, 0.0f);
            forest += trees;
            depth += is_sea ? d.config.sea_level - ground : 0.0f;
            c.floor_m = std::max(c.floor_m, surface);
            c.top_m = std::max(c.top_m,
                               surface + (trees > kForestPresence ? kCanopyHeightM : 0.0f));
            c.wave = std::max(c.wave, field_or(d.wave_energy, i, 0.0f));
        }
    }
    const float n = static_cast<float>(std::max((x1 - x0) * (z1 - z0), 1));
    c.fresh = static_cast<float>(fresh) / n;
    c.forest = forest / n;
    c.sea_depth_m = depth / n;
    return c;
}

} // namespace

HabitatGrid::HabitatGrid(const terrain::TerrainData& data) {
    const int hres = data.height.resolution();
    const int block = std::max(1, static_cast<int>(std::lround(kTargetCellM
                                                               / data.height.cell_size())));
    res_ = std::max(1, (hres - 1) / block);
    half_m_ = data.height.size() * 0.5f;
    cell_m_ = data.height.size() / static_cast<float>(res_);
    cells_.resize(static_cast<std::size_t>(res_) * static_cast<std::size_t>(res_));
    const bool has_ocean = terrain::recipe_for(data.config.world).has_ocean;
    const auto edge = [&](int i) {
        return static_cast<int>(static_cast<long long>(i) * (hres - 1) / res_);
    };
    for (int z = 0; z < res_; ++z) {
        for (int x = 0; x < res_; ++x) {
            // El borde derecho entra en las dos celdas vecinas: la superficie
            // interpolada entre muestras tampoco supera el máximo.
            HabitatCell& c = cells_[index(x, z)];
            c = reduce_block(data, has_ocean, edge(x), edge(x + 1) + 1, edge(z), edge(z + 1) + 1);
            const std::size_t mid =
                static_cast<std::size_t>((edge(z) + edge(z + 1)) / 2) * static_cast<std::size_t>(hres)
                + static_cast<std::size_t>((edge(x) + edge(x + 1)) / 2);
            if (mid < data.biome.size()) {
                c.biome = data.biome[mid];
            }
            if (data.light_res > 0 && !data.shadow.empty()) {
                const int lx = x * data.light_res / res_;
                const int lz = z * data.light_res / res_;
                c.sun = data.shadow[static_cast<std::size_t>(lz) * static_cast<std::size_t>(data.light_res)
                                    + static_cast<std::size_t>(lx)];
            }
        }
    }
    compute_clearance();
}

int HabitatGrid::to_cell(float w) const {
    return std::clamp(static_cast<int>(std::floor((w + half_m_) / cell_m_)), 0, res_ - 1);
}

const HabitatCell& HabitatGrid::at_world(float wx, float wz) const {
    return at(to_cell(wx), to_cell(wz));
}

float HabitatGrid::clearance_at(float wx, float wz) const {
    // Bilineal entre centros de celda: el eje del agua no va a saltos.
    const float gx = std::clamp((wx + half_m_) / cell_m_ - 0.5f, 0.0f, static_cast<float>(res_ - 1));
    const float gz = std::clamp((wz + half_m_) / cell_m_ - 0.5f, 0.0f, static_cast<float>(res_ - 1));
    const int x0 = static_cast<int>(gx);
    const int z0 = static_cast<int>(gz);
    const int x1 = std::min(x0 + 1, res_ - 1);
    const int z1 = std::min(z0 + 1, res_ - 1);
    const float fx = gx - static_cast<float>(x0);
    const float fz = gz - static_cast<float>(z0);
    const float near_row = clearance_[index(x0, z0)] * (1.0f - fx) + clearance_[index(x1, z0)] * fx;
    const float far_row = clearance_[index(x0, z1)] * (1.0f - fx) + clearance_[index(x1, z1)] * fx;
    return near_row * (1.0f - fz) + far_row * fz;
}

float HabitatGrid::max_top(float wx, float wz, float radius_m) const {
    float top = -1.0e9f;
    for (int z = to_cell(wz - radius_m); z <= to_cell(wz + radius_m); ++z) {
        for (int x = to_cell(wx - radius_m); x <= to_cell(wx + radius_m); ++x) {
            top = std::max(top, at(x, z).top_m);
        }
    }
    return top;
}

// Transformada de distancia de chaflán (3-4) en dos barridos.
void HabitatGrid::compute_clearance() {
    clearance_.assign(cells_.size(), 0.0f);
    const float far_m = 2.0f * half_m_;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        clearance_[i] = cells_[i].fresh >= kWaterCellFrac ? far_m : 0.0f;
    }
    const auto relax = [&](int x, int z, int dx, int dz) {
        const int nx = x + dx;
        const int nz = z + dz;
        const bool inside = nx >= 0 && nz >= 0 && nx < res_ && nz < res_;
        const float step = cell_m_ * (dx != 0 && dz != 0 ? 1.4142f : 1.0f);
        const float via = (inside ? clearance_[index(nx, nz)] : 0.0f) + step;
        clearance_[index(x, z)] = std::min(clearance_[index(x, z)], via);
    };
    for (int z = 0; z < res_; ++z) {
        for (int x = 0; x < res_; ++x) {
            relax(x, z, -1, 0);
            relax(x, z, 0, -1);
            relax(x, z, -1, -1);
            relax(x, z, 1, -1);
        }
    }
    for (int z = res_ - 1; z >= 0; --z) {
        for (int x = res_ - 1; x >= 0; --x) {
            relax(x, z, 1, 0);
            relax(x, z, 0, 1);
            relax(x, z, 1, 1);
            relax(x, z, -1, 1);
        }
    }
}

} // namespace fauna
