#include "terrain/lithosol.h"

#include "terrain/ecology_fields.h"
#include "terrain/value_noise.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace terrain {

namespace {

using eco_detail::smooth01;

// Pioneras de grieta: las primeras gramíneas y matas prenden a las pocas
// décadas de enfriarse la colada y a los pocos milenios ocupan todas las
// fisuras; sin suelo entre ellas no pasan de esta fracción de una pradera.
constexpr float kPioneerStartYr = 40.0f;
constexpr float kPioneerFullYr = 2500.0f;
constexpr float kPioneerHerb = 0.16f;
constexpr float kPioneerShrub = 0.16f;
// Césped continuo: el andosol delgado (ceniza meteorizada) cierra entre estas
// edades. Son las del césped de la paleta (kTurfSoil*Yr): lo que se pinta de
// verde debe llevar planta.
constexpr float kTurfLoYr = 1800.0f;
constexpr float kTurfHiYr = 7500.0f;
constexpr float kTurfHerb = 1.0f;
// Árbol: necesita más suelo que la hierba y no pasa del límite del bosque.
constexpr float kTreeLoYr = 3000.0f;
constexpr float kTreeHiYr = 12000.0f;
constexpr float kThinSoilTree = 0.6f;
// Pendiente que retiene el césped: ~43° en la base del roquedo y solo los
// rellanos junto a la nieve; más en la vaguada (coluvión) y menos en el
// espolón. La grieta aguanta paredes más empinadas.
constexpr float kRetainTanLow = 0.95f;
constexpr float kRetainTanHigh = 0.45f;
constexpr float kRetainHollow = 0.25f;
constexpr float kRetainRidge = 0.30f;
constexpr float kRetainPatch = 0.24f;
constexpr float kRetainSoft = 0.12f;
constexpr float kFissureTanLo = 0.9f;
constexpr float kFissureTanHi = 1.4f;
constexpr float kConcavityFull = 0.08f;
// Sondas del relieve (m).
constexpr float kSlopeProbeM = 6.0f;
constexpr float kConcavityProbeM = 30.0f;
constexpr float kPatchFreq = 0.006f; // 1/m

float log_ramp(float lo_yr, float hi_yr, float age_yr) noexcept {
    return smooth01(std::log10(lo_yr), std::log10(hi_yr), std::log10(std::max(age_yr, 1.0f)));
}

} // namespace

LithosolCover lithosol_cover(const LithosolSite& s) noexcept {
    const BiomeTraits& traits = biome_traits(s.biome);
    const float alt = glm::clamp(s.altitude, 0.0f, 1.0f);
    const float shape = glm::clamp(s.concavity / kConcavityFull, -1.0f, 1.0f);
    const float limit = std::lerp(kRetainTanLow, kRetainTanHigh, alt)
                      + (shape > 0.0f ? kRetainHollow : kRetainRidge) * shape
                      + kRetainPatch * (s.patch - 0.5f);
    const float retained =
        1.0f - smooth01(limit - kRetainSoft, limit + kRetainSoft, s.tan_slope);
    const float turf = smooth01(kTurfLoYr, kTurfHiYr, s.age_yr) * retained;
    // El frío acorta la estación: hacia la nieve quedan matas sueltas.
    const float season = 1.0f - smooth01(0.35f, 1.0f, alt);
    const float fissure = log_ramp(kPioneerStartYr, kPioneerFullYr, s.age_yr) * season
                        * (1.0f - smooth01(kFissureTanLo, kFissureTanHi, s.tan_slope));

    LithosolCover out;
    out.herb = traits.grass_cover
             * std::max(kPioneerHerb * fissure, kTurfHerb * turf * (0.35f + 0.65f * season));
    out.shrub = std::max(kPioneerShrub * fissure, turf * season);
    out.tree = kThinSoilTree * smooth01(kTreeLoYr, kTreeHiYr, s.age_yr) * retained
             * (1.0f - smooth01(-0.25f, 0.0f, s.altitude));
    return out;
}

LithosolMapper::LithosolMapper(const TerrainData& data) : data_(&data) {
    const auto side = static_cast<std::size_t>(std::max(data.litho_res, 0));
    active_ = data.config.world == WorldKind::Volcano && side >= 2
           && data.surface_age_yr.size() == side * side
           && data.biome.size() == data.material.size();
    tree_line_ = std::max(data.treeline_m > 0.0f ? data.treeline_m : data.config.treeline_m, 1.0f);
    const float snow = data.snow_line_m > 0.0f ? data.snow_line_m : data.config.snow_line_m;
    alpine_span_ = std::max(snow - tree_line_, 50.0f);
}

LithosolCover LithosolMapper::at(int x, int z) const {
    const Heightfield& hf = data_->height;
    const int res = hf.resolution();
    const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                        + static_cast<std::size_t>(x);
    if (!active_ || data_->material[i] != Material::Rock) {
        return {};
    }
    const float wx = hf.world_x(x);
    const float wz = hf.world_z(z);
    const float gx = (hf.sample(wx + kSlopeProbeM, wz) - hf.sample(wx - kSlopeProbeM, wz))
                   / (2.0f * kSlopeProbeM);
    const float gz = (hf.sample(wx, wz + kSlopeProbeM) - hf.sample(wx, wz - kSlopeProbeM))
                   / (2.0f * kSlopeProbeM);
    const float r = kConcavityProbeM;
    const float ring = 0.25f * (hf.sample(wx + r, wz) + hf.sample(wx - r, wz)
                                + hf.sample(wx, wz + r) + hf.sample(wx, wz - r));
    // Edad categórica, como en la ecología: la de la colada más cercana.
    const float k = static_cast<float>(data_->litho_res - 1) / static_cast<float>(res - 1);
    const auto ax = static_cast<std::size_t>(std::lround(static_cast<float>(x) * k));
    const auto az = static_cast<std::size_t>(std::lround(static_cast<float>(z) * k));

    LithosolSite site;
    site.age_yr = data_->surface_age_yr[az * static_cast<std::size_t>(data_->litho_res) + ax];
    site.tan_slope = std::sqrt(gx * gx + gz * gz);
    site.concavity = (ring - hf.at(x, z)) / r;
    site.altitude = (hf.at(x, z) - data_->config.sea_level - tree_line_) / alpine_span_;
    site.patch = value_noise(wx * kPatchFreq + 41.0f, wz * kPatchFreq - 13.0f);
    site.biome = data_->biome[i];
    return lithosol_cover(site);
}

} // namespace terrain
