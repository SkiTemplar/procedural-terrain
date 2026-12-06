// Contrato del mundo «fiordos»: costa glaciar con artesas en U inundadas por el mar.

#include "terrain/generator.h"
#include "terrain/glacial.h"
#include "terrain/preset.h"
#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#ifndef PT_PRESET_DIR
#error "fjord_tests necesita PT_PRESET_DIR (CMakeLists.txt)"
#endif

namespace {

terrain::TerrainConfig fjord_config(int resolution) {
    const auto preset = terrain::load_preset(std::string(PT_PRESET_DIR) + "/fiordos.json");
    terrain::TerrainConfig cfg = preset ? preset->config : terrain::TerrainConfig{};
    cfg.resolution = resolution;
    const float area_k = static_cast<float>(resolution) / 4096.0f;
    cfg.erosion_droplets = static_cast<int>(400000.0f * area_k * area_k);
    return cfg;
}

} // namespace

TEST(MundoFjord, RecetaDeCostaGlaciarConOceano) {
    const auto r = terrain::recipe_for(terrain::WorldKind::Fjord);
    EXPECT_TRUE(r.has_ocean);
    EXPECT_FALSE(r.crag_terraces);
    EXPECT_EQ(terrain::parse_world_kind("fiordos"), terrain::WorldKind::Fjord);
}

TEST(MotorGlaciar, TalladoEnUSobreValleEnVConSobreexcavacionAcotada) {
    // Valle en V sintético con pendiente hacia z = res - 1: el hielo nace en la
    // cabecera alta (z = 0) y baja por el eje x = res / 2.
    constexpr int kRes = 65;
    constexpr float kCell = 60.0f;
    std::vector<float> bed(static_cast<std::size_t>(kRes) * kRes);
    for (int z = 0; z < kRes; ++z) {
        const float axial = 1100.0f * (1.0f - static_cast<float>(z) / static_cast<float>(kRes - 1));
        for (int x = 0; x < kRes; ++x) {
            const float dx = std::abs(static_cast<float>(x - kRes / 2)) * kCell;
            bed[static_cast<std::size_t>(z) * kRes + x] = axial + 0.55f * dx;
        }
    }
    terrain::GlacialParams p;
    p.sea_bed_m = 0.0f;
    p.ela_m = {650.0f, 450.0f};
    p.years_per_cycle = 12000.0f;
    p.erosion_k = 1.5e-4f;
    p.overdeepening_ratio = 0.5f;

    const auto a = terrain::glaciate(bed, kRes, kCell, p);
    const auto b = terrain::glaciate(bed, kRes, kCell, p);
    EXPECT_EQ(a.bed, b.bed); // determinismo exacto
    EXPECT_GT(a.stats.max_ice_m, 40.0f);
    EXPECT_GT(a.stats.max_erosion_m, 15.0f);
    EXPECT_GT(a.stats.glaciated_fraction, 0.1f);
    for (float h : a.bed) {
        EXPECT_TRUE(std::isfinite(h));
    }
    // En un corte medio del valle, los flancos inmediatos se rebajan junto al
    // eje (ensanchamiento en artesa) y el eje baja respecto al V original.
    const int zm = kRes / 2;
    const int xc = kRes / 2;
    const auto at = [&](const std::vector<float>& v, int x) {
        return v[static_cast<std::size_t>(zm) * kRes + x];
    };
    EXPECT_LT(at(a.bed, xc), at(bed, xc) - 5.0f);
    EXPECT_LT(at(a.bed, xc - 2) + at(a.bed, xc + 2), at(bed, xc - 2) + at(bed, xc + 2) - 10.0f);
}

TEST(MundoFjord, GeneraCostaGlaciarDeterministaConFiordosProfundosYCumbres) {
    const auto cfg = fjord_config(256);
    const auto a = terrain::generate(cfg);
    const auto b = terrain::generate(cfg);
    EXPECT_EQ(terrain::heightfield_hash(a.height), terrain::heightfield_hash(b.height));
    EXPECT_EQ(a.material, b.material);

    const auto [lo, hi] = std::minmax_element(a.height.data().begin(), a.height.data().end());
    EXPECT_LT(*lo, cfg.sea_level - 40.0f);  // mar y canales profundos
    EXPECT_GT(*hi, cfg.sea_level + 500.0f); // paredes y cumbres glaciares

    const auto count = [&](terrain::Material m) {
        return std::count(a.material.begin(), a.material.end(), m);
    };
    EXPECT_GT(count(terrain::Material::Seabed), 0);
    EXPECT_GT(count(terrain::Material::Rock), 0);
    EXPECT_GT(count(terrain::Material::Snow), 0);
}
