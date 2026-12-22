#include "veg/shore_plants.h"

#include "terrain/value_noise.h"
#include "terrain/world_recipe.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace veg {

namespace {

using terrain::GrowthForm;
using terrain::Species;

constexpr float kTwoPi = 6.2831853f;

// Viento salino: pleno en la orilla, nulo a kSaltReachM tierra adentro
// (la deformación en bandera de los pinos costeros se ve en unos cientos de
// metros). Una ladera a sotavento recibe la fracción kLeeSalt.
constexpr float kSaltReachM = 420.0f;
constexpr float kSaltFullM = 60.0f;
constexpr float kLeeSalt = 0.25f;
constexpr float kFacingFull = 0.12f; // componente de la normal contra el viento
constexpr int kSaltStride = 8;       // celdas del heightfield por celda gruesa

// Hojas flotantes: calado en el que arraiga la planta y paso de la rejilla de
// siembra (una balsa ocupa unos 5 m).
constexpr float kFloatMinDepthM = 0.35f;
constexpr float kFloatMaxDepthM = 5.0f;
constexpr float kFloatStepM = 5.0f;
constexpr float kFloatClearM = 3.0f; // agua libre alrededor del centro
constexpr float kFloatDensity = 0.75f;

// Carrizal: altura sobre la lámina, calado y pendiente máximos.
constexpr float kReedAboveM = 0.45f;
constexpr float kReedDepthM = 0.6f;
constexpr float kReedMaxTan = 0.22f;
constexpr int kReedCells = 2;
constexpr float kReedDensity = 0.55f;

// Playa, en cota sobre el mar: el barrón coloniza la trasplaya (arena seca a
// menos de kBackshoreCells de la tierra con suelo), por encima de la pleamar;
// la deriva queda en la franja del último temporal.
constexpr float kMarramLoM = 0.6f;
constexpr float kMarramFullM = 1.4f;
constexpr int kBackshoreCells = 12;
constexpr float kMarramDensity = 0.30f;
constexpr float kDriftLoM = 0.7f;
constexpr float kDriftHiM = 2.2f;
constexpr float kStrandMaxTan = 0.45f;

float hash01(int x, int z, std::uint32_t salt) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u
                    + static_cast<std::uint32_t>(z) * 668265263u + salt * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

std::size_t cell_index(int x, int z, int res) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
         + static_cast<std::size_t>(x);
}

bool plantable(const terrain::TerrainData& data) {
    const std::size_t n = data.height.data().size();
    return terrain::recipe_for(data.config.world).has_life && data.biome.size() == n
        && data.material.size() == n && data.hydrology.water_level.size() == n;
}

float slope_tan(const terrain::Heightfield& hf, int x, int z) {
    const glm::vec3 n = hf.normal_at(x, z);
    return std::sqrt(std::max(0.0f, 1.0f - n.y * n.y)) / std::max(n.y, 1e-3f);
}

// Transformada de distancia 3-4 (chamfer) en celdas; 0 donde `source`.
std::vector<float> chamfer_distance(const std::vector<std::uint8_t>& source, int res) {
    std::vector<float> d(source.size());
    std::transform(source.begin(), source.end(), d.begin(),
                   [](std::uint8_t s) { return s != 0 ? 0.0f : 1.0e6f; });
    const auto relax = [&](int x, int z, int dx, int dz, float w) {
        const int nx = x + dx;
        const int nz = z + dz;
        if (nx >= 0 && nz >= 0 && nx < res && nz < res) {
            float& c = d[cell_index(x, z, res)];
            c = std::min(c, d[cell_index(nx, nz, res)] + w);
        }
    };
    const auto sweep = [&](int x, int z, int s) {
        relax(x, z, -s, 0, 1.0f);
        relax(x, z, 0, -s, 1.0f);
        relax(x, z, -s, -s, 1.414f);
        relax(x, z, s, -s, 1.414f);
    };
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            sweep(x, z, 1);
        }
    }
    for (int z = res - 1; z >= 0; --z) {
        for (int x = res - 1; x >= 0; --x) {
            sweep(x, z, -1);
        }
    }
    return d;
}

// Lago con calado para la planta en el centro y a kFloatClearM alrededor.
bool still_water(const terrain::TerrainData& data, int x, int z, int reach) {
    static constexpr int kOff[5][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    const int res = data.height.resolution();
    for (const auto& o : kOff) {
        const int nx = x + o[0] * reach;
        const int nz = z + o[1] * reach;
        if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
            return false;
        }
        const std::size_t i = cell_index(nx, nz, res);
        const float wl = data.hydrology.water_level[i];
        const float depth = wl - data.height.data()[i];
        if (std::isnan(wl) || depth < kFloatMinDepthM || depth > kFloatMaxDepthM
            || data.hydrology.lake.empty() || data.hydrology.lake[i] == 0) {
            return false;
        }
    }
    return true;
}

// Lámina quieta más cercana a la celda de orilla (NaN si no hay a la vista).
float shore_level(const terrain::TerrainData& data, int x, int z) {
    const int res = data.height.resolution();
    float level = std::nanf("");
    for (int dz = -kReedCells; dz <= kReedCells; ++dz) {
        for (int dx = -kReedCells; dx <= kReedCells; ++dx) {
            const int nx = std::clamp(x + dx, 0, res - 1);
            const int nz = std::clamp(z + dz, 0, res - 1);
            const std::size_t i = cell_index(nx, nz, res);
            const float wl = data.hydrology.water_level[i];
            if (std::isnan(wl)) {
                continue;
            }
            if (!data.hydrology.whitewater.empty() && data.hydrology.whitewater[i] != 0) {
                return std::nanf(""); // rápido o cascada: no arraiga
            }
            level = std::isnan(level) ? wl : std::min(level, wl);
        }
    }
    return level;
}

// Cercanía [0, 1] a la tierra con suelo (trasplaya) de una celda de arena: 1
// si la hay a un tercio de kBackshoreCells, 0 si no la hay en ese radio.
float backshore(const terrain::TerrainData& data, int x, int z) {
    static constexpr int kDir[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1},
                                       {1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
    const int res = data.height.resolution();
    for (int ring = 1; ring <= 3; ++ring) {
        const int r = ring * kBackshoreCells / 3;
        for (const auto& d : kDir) {
            const int nx = std::clamp(x + d[0] * r, 0, res - 1);
            const int nz = std::clamp(z + d[1] * r, 0, res - 1);
            const terrain::Material m = data.material[cell_index(nx, nz, res)];
            if (m == terrain::Material::Grass || m == terrain::Material::Forest) {
                return static_cast<float>(4 - ring) / 3.0f;
            }
        }
    }
    return 0.0f;
}

PlantSite make_site(Species s, const glm::vec3& p, float scale, int x, int z,
                    std::uint32_t salt) {
    return {s, p, scale, hash01(x, z, salt) * kTwoPi, 0.85f + 0.30f * hash01(x, z, salt + 1)};
}

} // namespace

CoastNiche::CoastNiche(const terrain::TerrainData& data) : size_m_(data.config.size_m) {
    const terrain::Heightfield& hf = data.height;
    if (!terrain::recipe_for(data.config.world).has_ocean) {
        return;
    }
    res_ = (hf.resolution() - 1) / kSaltStride + 1;
    std::vector<std::uint8_t> sea(static_cast<std::size_t>(res_) * res_);
    for (int z = 0; z < res_; ++z) {
        for (int x = 0; x < res_; ++x) {
            sea[cell_index(x, z, res_)] =
                hf.at(x * kSaltStride, z * kSaltStride) <= data.config.sea_level ? 1 : 0;
        }
    }
    const std::vector<float> dist = chamfer_distance(sea, res_);
    const float cell = hf.cell_size() * kSaltStride;
    salt_.resize(sea.size());
    for (int z = 0; z < res_; ++z) {
        for (int x = 0; x < res_; ++x) {
            const std::size_t i = cell_index(x, z, res_);
            const float near = 1.0f - glm::smoothstep(kSaltFullM, kSaltReachM, dist[i] * cell);
            const int x0 = std::max(x - 1, 0), x1 = std::min(x + 1, res_ - 1);
            const int z0 = std::max(z - 1, 0), z1 = std::min(z + 1, res_ - 1);
            const auto h = [&](int cx, int cz) {
                return hf.at(cx * kSaltStride, cz * kSaltStride);
            };
            const glm::vec2 grad{(h(x1, z) - h(x0, z)) / (static_cast<float>(x1 - x0) * cell),
                                 (h(x, z1) - h(x, z0)) / (static_cast<float>(z1 - z0) * cell)};
            // El terreno sube en el sentido del viento: cara de barlovento.
            const float facing = glm::dot(grad, data.wind);
            const float open = glm::smoothstep(-kFacingFull, kFacingFull, facing);
            salt_[i] = near * glm::mix(kLeeSalt, 1.0f, open);
        }
    }
}

float CoastNiche::at(float wx, float wz) const {
    if (salt_.empty()) {
        return 0.0f;
    }
    const float k = static_cast<float>(res_ - 1) / size_m_;
    const float fx = std::clamp((wx + size_m_ * 0.5f) * k, 0.0f, static_cast<float>(res_ - 1));
    const float fz = std::clamp((wz + size_m_ * 0.5f) * k, 0.0f, static_cast<float>(res_ - 1));
    const int x0 = std::min(static_cast<int>(fx), res_ - 2);
    const int z0 = std::min(static_cast<int>(fz), res_ - 2);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    return glm::mix(
        glm::mix(salt_[cell_index(x0, z0, res_)], salt_[cell_index(x0 + 1, z0, res_)], tx),
        glm::mix(salt_[cell_index(x0, z0 + 1, res_)], salt_[cell_index(x0 + 1, z0 + 1, res_)], tx),
        tz);
}

bool water_within(const terrain::TerrainData& data, int x, int z, int cells) {
    const int res = data.height.resolution();
    for (int dz = -cells; dz <= cells; ++dz) {
        for (int dx = -cells; dx <= cells; ++dx) {
            const int nx = std::clamp(x + dx, 0, res - 1);
            const int nz = std::clamp(z + dz, 0, res - 1);
            if (!std::isnan(data.hydrology.water_level[cell_index(nx, nz, res)])) {
                return true;
            }
        }
    }
    return false;
}

std::vector<PlantSite> floating_plants(const terrain::TerrainData& data) {
    std::vector<PlantSite> out;
    if (!plantable(data)) {
        return out;
    }
    const terrain::Heightfield& hf = data.height;
    const int res = hf.resolution();
    const std::uint32_t salt = data.config.seed + 101u;
    const int step = std::max(1, static_cast<int>(std::lround(kFloatStepM / hf.cell_size())));
    const int reach = std::max(1, static_cast<int>(std::lround(kFloatClearM / hf.cell_size())));
    for (int z = 0; z < res; z += step) {
        for (int x = 0; x < res; x += step) {
            const auto species = terrain::pick_species(data.biome[cell_index(x, z, res)],
                                                       GrowthForm::Floating, {}, 0.0f);
            if (!species || !still_water(data, x, z, reach)) {
                continue;
            }
            const float jitter = 0.5f * static_cast<float>(step - 1) * hf.cell_size();
            const float wx = hf.world_x(x) + (2.0f * hash01(x, z, salt) - 1.0f) * jitter;
            const float wz = hf.world_z(z) + (2.0f * hash01(x, z, salt + 1) - 1.0f) * jitter;
            // Corros de ~25 m; junto a la orilla el corro es más cerrado.
            const float patch = terrain::value_noise(wx * 0.04f + 17.0f, wz * 0.04f - 3.0f);
            const float margin = water_within(data, x, z, 0)
                                         && !still_water(data, x, z, 4 * reach) ? 0.18f : 0.0f;
            const float cover = kFloatDensity * glm::smoothstep(0.50f, 0.68f, patch + margin);
            if (hash01(x, z, salt + 2) >= cover) {
                continue;
            }
            const glm::vec3 p{wx, data.hydrology.water_level[cell_index(x, z, res)], wz};
            out.push_back(make_site(*species, p, 0.7f + 0.6f * hash01(x, z, salt + 3), x, z,
                                    salt + 4));
        }
    }
    return out;
}

std::vector<PlantSite> reed_beds(const terrain::TerrainData& data,
                                 const terrain::DetailSampler& sampler) {
    std::vector<PlantSite> out;
    if (!plantable(data)) {
        return out;
    }
    const terrain::Heightfield& hf = data.height;
    const int res = hf.resolution();
    const std::uint32_t salt = data.config.seed + 211u;
    for (int z = kReedCells; z < res - kReedCells; ++z) {
        for (int x = kReedCells; x < res - kReedCells; ++x) {
            const float roll = hash01(x, z, salt);
            if (roll >= kReedDensity) {
                continue;
            }
            const auto species = terrain::pick_species(data.biome[cell_index(x, z, res)],
                                                       GrowthForm::Emergent, {}, 0.0f);
            if (!species || hf.at(x, z) <= data.config.sea_level + 0.3f) {
                continue;
            }
            const float level = shore_level(data, x, z);
            const float above = hf.at(x, z) - level;
            if (std::isnan(level) || above > kReedAboveM || above < -kReedDepthM
                || slope_tan(hf, x, z) > kReedMaxTan) {
                continue;
            }
            const float wx = hf.world_x(x) + (hash01(x, z, salt + 1) - 0.5f) * hf.cell_size();
            const float wz = hf.world_z(z) + (hash01(x, z, salt + 2) - 0.5f) * hf.cell_size();
            // El carrizal va a manchas de ~30 m con calvas entre ellas.
            const float patch = terrain::value_noise(wx * 0.035f - 5.0f, wz * 0.035f + 23.0f);
            if (roll >= kReedDensity * glm::smoothstep(0.38f, 0.60f, patch)) {
                continue;
            }
            out.push_back(make_site(*species, {wx, sampler.height(wx, wz) - 0.05f, wz},
                                    0.7f + 0.6f * hash01(x, z, salt + 3), x, z, salt + 4));
        }
    }
    return out;
}

std::vector<PlantSite> strand_plants(const terrain::TerrainData& data,
                                     const terrain::DetailSampler& sampler) {
    std::vector<PlantSite> out;
    if (!plantable(data) || !terrain::recipe_for(data.config.world).has_ocean
        || data.wave_energy.size() != data.material.size()) {
        return out;
    }
    const terrain::Heightfield& hf = data.height;
    const int res = hf.resolution();
    const std::uint32_t salt = data.config.seed + 307u;
    constexpr auto marram = static_cast<std::size_t>(Species::AtlanticMarram);
    constexpr auto drift = static_cast<std::size_t>(Species::AtlanticDriftwood);
    for (int z = 1; z < res - 1; ++z) {
        for (int x = 1; x < res - 1; ++x) {
            const std::size_t i = cell_index(x, z, res);
            const float energy = data.wave_energy[i];
            if (data.material[i] != terrain::Material::Sand || energy <= 0.0f
                || slope_tan(hf, x, z) > kStrandMaxTan) {
                continue;
            }
            const auto w = terrain::species_weights(data.biome[i], GrowthForm::Strand, {});
            const float h = hf.at(x, z) - data.config.sea_level;
            const float wx = hf.world_x(x) + (hash01(x, z, salt + 1) - 0.5f) * hf.cell_size();
            const float wz = hf.world_z(z) + (hash01(x, z, salt + 2) - 0.5f) * hf.cell_size();
            const float dune = terrain::value_noise(wx * 0.05f + 2.0f, wz * 0.05f - 31.0f);
            const float marram_p = w[marram] * kMarramDensity * backshore(data, x, z)
                                 * glm::smoothstep(kMarramLoM, kMarramFullM, h)
                                 * glm::smoothstep(0.30f, 0.60f, dune);
            const float drift_p =
                h > kDriftLoM && h < kDriftHiM ? w[drift] * std::sqrt(energy) : 0.0f;
            const float roll = hash01(x, z, salt);
            if (roll >= marram_p + drift_p) {
                continue;
            }
            const bool grass = roll < marram_p;
            const float size = hash01(x, z, salt + 3);
            out.push_back(make_site(grass ? Species::AtlanticMarram : Species::AtlanticDriftwood,
                                    {wx, sampler.height(wx, wz) - (grass ? 0.04f : 0.08f), wz},
                                    grass ? 0.7f + 0.6f * size : 0.5f + 0.9f * size * size, x, z,
                                    salt + 4));
        }
    }
    return out;
}

} // namespace veg
