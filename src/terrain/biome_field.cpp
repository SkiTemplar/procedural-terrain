#include "terrain/biome_field.h"

#include "terrain/ecology_fields.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace terrain {

namespace {

using eco_detail::bilinear;
using eco_detail::box_blur;
using eco_detail::smooth01;

// Ribera: alcance horizontal de las raíces de los freatofitos sobre la
// llanura de inundación y desnivel sobre la lámina hasta el que llega el
// freático del cauce (HAND de 4-6 m en los bosques de galería).
constexpr float kRiparianReachM = 45.0f;
constexpr float kRiparianRiseM = 5.0f;
// Escala del clima regional: la lluvia que decide el bioma es la de la
// región (~3 km), no la de una ladera concreta.
constexpr float kRegionalRadiusM = 1500.0f;
constexpr int kRegionalDownsample = 8;
// Perturbación de la lluvia regional en el umbral (±25 % por la
// perturbación de borde): ecotono en mosaico, no en curva de nivel.
constexpr float kPrecipJitter = 0.25f;
// Tabla de PET por temperatura del mes cálido.
constexpr float kPetTableMinC = -20.0f;
constexpr float kPetTableMaxC = 45.0f;
constexpr float kPetTableStepC = 0.1f;
// Nicho: escala de la ladera para la umbría, pendientes de suelo pedregoso y
// componente horizontal de la normal que ya es umbría plena.
constexpr float kNicheSlopeM = 10.0f;
constexpr float kRockyTanLo = 0.45f;
constexpr float kRockyTanHi = 1.0f;
constexpr float kShadeFull = 0.5f;
// Radio del ecotono en el color del suelo.
constexpr float kLookBlendM = 12.0f;

std::size_t cell_index(int x, int z, int res) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
         + static_cast<std::size_t>(x);
}

// Media por bloques k×k de un grid res² (el último bloque absorbe el resto).
std::vector<float> downsample(const std::vector<float>& f, int res, int k, int& out_res) {
    out_res = std::max(2, res / k);
    std::vector<float> out(static_cast<std::size_t>(out_res) * static_cast<std::size_t>(out_res),
                           0.0f);
    std::vector<int> count(out.size(), 0);
    for (int z = 0; z < res; ++z) {
        const int cz = std::min(z / k, out_res - 1);
        for (int x = 0; x < res; ++x) {
            const int cx = std::min(x / k, out_res - 1);
            out[cell_index(cx, cz, out_res)] += f[cell_index(x, z, res)];
            ++count[cell_index(cx, cz, out_res)];
        }
    }
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] /= static_cast<float>(std::max(count[i], 1));
    }
    return out;
}

// Transformada de distancia de chaflán (1, √2) en dos pasadas que arrastra
// la cota de la lámina de la fuente más cercana.
void chamfer_pass(std::vector<float>& dist, std::vector<float>& level, int res, bool forward) {
    constexpr float kDiag = 1.41421356f;
    const int step = forward ? 1 : -1;
    const int z0 = forward ? 0 : res - 1;
    const int z1 = forward ? res : -1;
    for (int z = z0; z != z1; z += step) {
        for (int x = z0; x != z1; x += step) {
            const std::size_t i = cell_index(x, z, res);
            const int nb[4][3] = {{-step, 0, 0}, {-step, -step, 1}, {0, -step, 0}, {step, -step, 1}};
            for (const auto& d : nb) {
                const int nx = x + d[0];
                const int nz = z + d[1];
                if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                    continue;
                }
                const std::size_t j = cell_index(nx, nz, res);
                const float cand = dist[j] + (d[2] != 0 ? kDiag : 1.0f);
                if (cand < dist[i]) {
                    dist[i] = cand;
                    level[i] = level[j];
                }
            }
        }
    }
}

GroundLook look_sum(const GroundLook& a, const GroundLook& b) {
    return {a.grass + b.grass,         a.floor + b.floor,
            a.litter + b.litter,       a.bare_soil + b.bare_soil,
            a.drought_bare + b.drought_bare, a.grass_cover + b.grass_cover,
            a.succession_yr + std::log10(std::max(b.succession_yr, 1.0f)),
            a.gap_regrowth + b.gap_regrowth,
            a.heath_cover + b.heath_cover,
            a.scrub_cover + b.scrub_cover};
}

} // namespace

std::vector<float> riparian_niche(const TerrainData& data) {
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    const std::size_t n = hf.data().size();
    const auto& wl = data.hydrology.water_level;
    const float sea = data.config.sea_level;
    constexpr float kFar = std::numeric_limits<float>::max() * 0.5f;
    std::vector<float> dist(n, kFar);
    std::vector<float> level(n, 0.0f);
    if (wl.size() != n) {
        return std::vector<float>(n, 0.0f);
    }
    for (std::size_t i = 0; i < n; ++i) {
        if (!std::isnan(wl[i]) && wl[i] > sea + 0.05f) {
            dist[i] = 0.0f;
            level[i] = wl[i];
        }
    }
    chamfer_pass(dist, level, res, true);
    chamfer_pass(dist, level, res, false);
    const float cell = hf.cell_size();
    std::vector<float> niche(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        if (dist[i] >= kFar) {
            continue;
        }
        const float d_m = dist[i] * cell;
        const float rise = hf.data()[i] - level[i];
        niche[i] = (1.0f - smooth01(0.5f * kRiparianReachM, kRiparianReachM, d_m))
                 * (1.0f - smooth01(0.4f * kRiparianRiseM, kRiparianRiseM, rise));
    }
    return niche;
}

Niche site_niche(const TerrainData& data, const EcoClimate& climate, int x, int z,
                 float riparian) {
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    const int k = std::max(1, static_cast<int>(std::lround(kNicheSlopeM / hf.cell_size())));
    const int x0 = std::max(x - k, 0);
    const int x1 = std::min(x + k, res - 1);
    const int z0 = std::max(z - k, 0);
    const int z1 = std::min(z + k, res - 1);
    const float cell = hf.cell_size();
    const float gx = (hf.at(x1, z) - hf.at(x0, z)) / (static_cast<float>(std::max(x1 - x0, 1)) * cell);
    const float gz = (hf.at(x, z1) - hf.at(x, z0)) / (static_cast<float>(std::max(z1 - z0, 1)) * cell);
    const glm::vec3 n = glm::normalize(glm::vec3{-gx, 1.0f, -gz});
    const float az = kSunAzimuthDeg * 0.01745329f;
    const float facing = n.x * std::cos(az) + n.z * std::sin(az);

    const float h = hf.at(x, z) - data.config.sea_level;
    const float warm = climate.sea_temp_c - kLapseRateCPerM * std::max(h, 0.0f);
    Niche out;
    out.riparian = glm::clamp(riparian, 0.0f, 1.0f);
    out.shade = glm::clamp(-facing / kShadeFull, -1.0f, 1.0f);
    out.cold = niche_cold(warm, climate.annual_range_c);
    out.rocky = smooth01(kRockyTanLo, kRockyTanHi, std::sqrt(gx * gx + gz * gz));
    out.continental = niche_continental(climate.annual_range_c);
    return out;
}

BiomeMapper::BiomeMapper(const TerrainData& data, const EcoClimate& climate)
    : data_(&data), climate_(climate) {
    const int pres = data.precip_res;
    if (pres >= 2
        && data.precipitation.size() == static_cast<std::size_t>(pres) * static_cast<std::size_t>(pres)) {
        regional_ = downsample(data.precipitation, pres, kRegionalDownsample, regional_res_);
        const float coarse_m = data.height.size() / static_cast<float>(regional_res_ - 1);
        box_blur(regional_, regional_res_,
                 std::max(1, static_cast<int>(std::lround(kRegionalRadiusM / coarse_m))), 2);
    }
    const auto steps =
        static_cast<std::size_t>((kPetTableMaxC - kPetTableMinC) / kPetTableStepC) + 1;
    pet_table_.resize(steps);
    for (std::size_t k = 0; k < steps; ++k) {
        pet_table_[k] = thornthwaite_pet_mm(kPetTableMinC + static_cast<float>(k) * kPetTableStepC,
                                            climate.annual_range_c);
    }
    riparian_ = riparian_niche(data);
}

float BiomeMapper::regional_precip_mm(int x, int z) const {
    if (regional_res_ < 2) {
        return climate_.mean_precip_mm;
    }
    const float k = static_cast<float>(regional_res_ - 1)
                  / static_cast<float>(data_->height.resolution() - 1);
    const float rel = bilinear(regional_, regional_res_, static_cast<float>(x) * k,
                               static_cast<float>(z) * k);
    return climate_.mean_precip_mm * std::max(rel, 0.0f);
}

float BiomeMapper::pet_mm(float warm_month_c) const {
    const float f = glm::clamp((warm_month_c - kPetTableMinC) / kPetTableStepC, 0.0f,
                               static_cast<float>(pet_table_.size() - 1));
    const auto k0 = std::min(static_cast<std::size_t>(f), pet_table_.size() - 2);
    return std::lerp(pet_table_[k0], pet_table_[k0 + 1], f - static_cast<float>(k0));
}

BiomeClimate BiomeMapper::climate_at(int x, int z, float warm_month_c, float precip_k) const {
    BiomeClimate c;
    c.warm_month_c = warm_month_c;
    c.annual_range_c = climate_.annual_range_c;
    c.precip_mm = regional_precip_mm(x, z) * precip_k;
    c.pet_mm = pet_mm(warm_month_c);
    return c;
}

BiomeMapper::Cell BiomeMapper::classify(int x, int z, const EcoCell& eco,
                                        const EcoInputs& in) const {
    const BiomeClimate c =
        climate_at(x, z, eco.tree_temp_c, std::exp(kPrecipJitter * glm::clamp(in.edge, -1.0f, 1.0f)));
    Cell out;
    out.biome = classify_site(c, eco.waterlog);
    out.forest = std::min(eco.forest, canopy_cap(out.biome, in.phreatic, in.surface_age_yr));
    return out;
}

Biome BiomeMapper::zonal(int x, int z) const {
    const float h = data_->height.at(x, z) - data_->config.sea_level;
    const float warm = climate_.sea_temp_c - kLapseRateCPerM * std::max(h, 0.0f);
    return classify_biome(climate_at(x, z, warm, 1.0f));
}

Biome biome_near(const TerrainData& data, float wx, float wz) {
    const Heightfield& hf = data.height;
    if (data.biome.size() != hf.data().size()) {
        return Biome::TemperateForest;
    }
    const int res = hf.resolution();
    const float half = hf.size() * 0.5f;
    const float inv = 1.0f / hf.cell_size();
    const int x = std::clamp(static_cast<int>(std::lround((wx + half) * inv)), 0, res - 1);
    const int z = std::clamp(static_cast<int>(std::lround((wz + half) * inv)), 0, res - 1);
    return data.biome[cell_index(x, z, res)];
}

GroundLook ground_look_at(const TerrainData& data, float wx, float wz) {
    constexpr float kD = kLookBlendM;
    constexpr float kOffsets[5][2] = {{0.0f, 0.0f}, {kD, kD}, {-kD, kD}, {kD, -kD}, {-kD, -kD}};
    GroundLook acc{};
    acc.grass_cover = 0.0f;
    acc.succession_yr = 0.0f;
    for (const auto& o : kOffsets) {
        acc = look_sum(acc, ground_look(biome_near(data, wx + o[0], wz + o[1])));
    }
    constexpr float kInv = 1.0f / 5.0f;
    return {acc.grass * kInv,     acc.floor * kInv,        acc.litter * kInv,
            acc.bare_soil * kInv, acc.drought_bare * kInv, acc.grass_cover * kInv,
            std::pow(10.0f, acc.succession_yr * kInv), acc.gap_regrowth * kInv,
            acc.heath_cover * kInv, acc.scrub_cover * kInv};
}

BiomeReport biome_report(const TerrainData& data) {
    BiomeReport r;
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    if (data.biome.size() != hf.data().size() || data.forest_density.size() != hf.data().size()) {
        return r;
    }
    const EcoClimate climate = make_eco_climate(data.config);
    const std::vector<float> riparian = riparian_niche(data);
    const int stride = std::max(1, res / 1024);
    std::array<std::size_t, kBiomeCount> count{};
    std::array<double, kBiomeCount> canopy{};
    double canopy_total = 0.0;
    double tree_total = 0.0;
    for (int z = 0; z < res; z += stride) {
        for (int x = 0; x < res; x += stride) {
            const std::size_t i = cell_index(x, z, res);
            const float h = hf.data()[i];
            const float wl = data.hydrology.water_level[i];
            if (h <= data.config.sea_level || (!std::isnan(wl) && wl > h + 0.05f)) {
                continue;
            }
            const auto b = static_cast<std::size_t>(data.biome[i]);
            const float fd = data.forest_density[i];
            ++count[b];
            canopy[b] += fd;
            canopy_total += fd;
            ++r.land_cells;
            if (fd < 0.01f) {
                continue;
            }
            const auto w = species_weights(data.biome[i], GrowthForm::Tree,
                                           site_niche(data, climate, x, z, riparian[i]));
            float sum = 0.0f;
            for (const float v : w) {
                sum += v;
            }
            for (std::size_t s = 0; s < kSpeciesCount && sum > 0.0f; ++s) {
                r.tree_share[s] += static_cast<double>(fd * w[s] / sum);
            }
            tree_total += sum > 0.0f ? fd : 0.0f;
        }
    }
    const double land = static_cast<double>(std::max<std::size_t>(r.land_cells, 1));
    for (std::size_t b = 0; b < kBiomeCount; ++b) {
        r.land_pct[b] = 100.0 * static_cast<double>(count[b]) / land;
        r.canopy_mean[b] = count[b] > 0 ? canopy[b] / static_cast<double>(count[b]) : 0.0;
    }
    r.canopy_mean_land = canopy_total / land;
    for (double& s : r.tree_share) {
        s = tree_total > 0.0 ? 100.0 * s / tree_total : 0.0;
    }
    return r;
}

} // namespace terrain
