#include "terrain/valley_fog.h"

#include "terrain/world_recipe.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace terrain {

namespace {

// Distancia desde la que el aire frío drena hasta un fondo.
constexpr float kDrainRadiusM = 350.0f;
// Alcance del vapor de una lámina de agua sobre la orilla.
constexpr float kVaporRadiusM = 220.0f;
// Escala a la que el aire en calma mezcla la humedad que sale del suelo.
constexpr float kSoilMixM = 700.0f;
// Peso de cada fuente: el agua libre evapora sin límite; el suelo, según lo
// que le queda tras el déficit hídrico; el mar, templado, casi no da niebla
// de irradiación.
constexpr float kSoilWeight = 0.45f;
constexpr float kWaterWeight = 1.6f;
constexpr float kSeaWeight = 0.15f;

using Grid = std::vector<float>;

std::size_t at(int x, int z, int res) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
         + static_cast<std::size_t>(x);
}

// Aplica `op(línea, i)` por filas y luego por columnas.
template <typename Op>
Grid separable(const Grid& src, int res, Op op) {
    Grid rows(src.size());
    Grid out(src.size());
    Grid line(static_cast<std::size_t>(res));
    for (int z = 0; z < res; ++z) {
        std::copy_n(src.begin() + static_cast<std::ptrdiff_t>(at(0, z, res)), res, line.begin());
        for (int x = 0; x < res; ++x) {
            rows[at(x, z, res)] = op(line, x);
        }
    }
    for (int x = 0; x < res; ++x) {
        for (int z = 0; z < res; ++z) {
            line[static_cast<std::size_t>(z)] = rows[at(x, z, res)];
        }
        for (int z = 0; z < res; ++z) {
            out[at(x, z, res)] = op(line, z);
        }
    }
    return out;
}

Grid window_min(const Grid& src, int res, int radius) {
    return separable(src, res, [&](const Grid& line, int i) {
        const auto first = line.begin() + std::max(i - radius, 0);
        const auto last = line.begin() + std::min(i + radius + 1, res);
        return *std::min_element(first, last);
    });
}

Grid gaussian(const Grid& src, int res, float sigma) {
    const int radius = std::max(1, static_cast<int>(std::ceil(2.5f * sigma)));
    Grid kernel(static_cast<std::size_t>(radius) + 1);
    for (int k = 0; k <= radius; ++k) {
        const float t = static_cast<float>(k) / sigma;
        kernel[static_cast<std::size_t>(k)] = std::exp(-0.5f * t * t);
    }
    return separable(src, res, [&](const Grid& line, int i) {
        float sum = 0.0f;
        float weight = 0.0f;
        for (int k = std::max(i - radius, 0); k <= std::min(i + radius, res - 1); ++k) {
            const float w = kernel[static_cast<std::size_t>(std::abs(k - i))];
            sum += line[static_cast<std::size_t>(k)] * w;
            weight += w;
        }
        return sum / weight;
    });
}

// Humedad del suelo [0,1] en (u, v) del dominio: 1 − déficit hídrico.
float soil_moisture(const TerrainData& data, float u, float v) {
    if (data.dryness.empty() || data.precip_res < 1) {
        return 0.0f;
    }
    const auto cell = [&](float t) {
        return std::clamp(static_cast<int>(std::lround(t * static_cast<float>(data.precip_res - 1))),
                          0, data.precip_res - 1);
    };
    return std::clamp(1.0f - data.dryness[at(cell(u), cell(v), data.precip_res)], 0.0f, 1.0f);
}

} // namespace

ValleyFogField compute_valley_fog(const TerrainData& data, int res) {
    const WorldRecipe recipe = recipe_for(data.config.world);
    if (!recipe.has_water || !recipe.has_atmosphere || res < 2) {
        return {};
    }
    const int src_res = data.height.resolution();
    const float sea = data.config.sea_level;
    const auto& level = data.hydrology.water_level;
    const std::size_t count = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    Grid ground(count);
    Grid soil(count);
    Grid water(count);
    const auto source = [&](int i) {
        return static_cast<int>(static_cast<long long>(i) * (src_res - 1) / (res - 1));
    };
    for (int z = 0; z < res; ++z) {
        const int z0 = source(z);
        const int z1 = std::max(z0 + 1, std::min(source(z + 1), src_res));
        for (int x = 0; x < res; ++x) {
            const int x0 = source(x);
            const int x1 = std::max(x0 + 1, std::min(source(x + 1), src_res));
            float lowest = data.height.at(x0, z0);
            int wet = 0;
            int cells = 0;
            for (int sz = z0; sz < z1 && sz < src_res; ++sz) {
                for (int sx = x0; sx < x1 && sx < src_res; ++sx) {
                    lowest = std::min(lowest, data.height.at(sx, sz));
                    wet += !level.empty() && std::isfinite(level[at(sx, sz, src_res)]) ? 1 : 0;
                    ++cells;
                }
            }
            const std::size_t i = at(x, z, res);
            const bool is_sea = recipe.has_ocean && lowest < sea;
            ground[i] = recipe.has_ocean ? std::max(lowest, sea) : lowest;
            soil[i] = is_sea ? 0.0f
                             : soil_moisture(data, static_cast<float>(x) / static_cast<float>(res - 1),
                                             static_cast<float>(z) / static_cast<float>(res - 1));
            water[i] = is_sea ? kSeaWeight
                              : kWaterWeight * static_cast<float>(wet)
                                    / static_cast<float>(std::max(cells, 1));
        }
    }

    const float cell_m = data.config.size_m / static_cast<float>(res - 1);
    const int drain = std::max(1, static_cast<int>(std::lround(kDrainRadiusM / cell_m)));
    ValleyFogField field;
    field.res = res;
    field.floor_m = gaussian(window_min(ground, res, drain), res,
                             0.5f * static_cast<float>(drain));
    const Grid vapor = gaussian(water, res, std::max(0.5f, kVaporRadiusM / cell_m));
    const Grid damp = gaussian(soil, res, std::max(0.5f, kSoilMixM / cell_m));
    field.amount.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        field.amount[i] = std::clamp(kSoilWeight * damp[i] + vapor[i], 0.0f, 1.0f);
    }
    return field;
}

} // namespace terrain
