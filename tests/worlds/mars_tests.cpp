// Contracts for the composed Martian world: chronological impacts, dry
// surface, geological relief, and deterministic generation.
#include "terrain/barren.h"
#include "terrain/world_recipe.h"
#include "terrain/worlds/mars.h"
#include "terrain/preset.h"

#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {
terrain::TerrainConfig mars_config() {
    auto preset = terrain::load_preset(std::string(PT_PRESET_DIR) + "/marte.json");
    auto cfg = preset ? preset->config : terrain::TerrainConfig{};
    cfg.resolution = 128;
    cfg.size_m = 4000.0f;
    return cfg;
}
const terrain::TerrainData& mars_world() {
    static const auto data = terrain::generate(mars_config());
    return data;
}
}

TEST(MundoMars, EsUnRecorteSinOceano) {
    const auto r = terrain::recipe_for(terrain::WorldKind::Mars);
    EXPECT_FALSE(r.has_ocean);
    EXPECT_FALSE(r.has_water);
    EXPECT_FALSE(r.has_life);
    EXPECT_TRUE(r.has_atmosphere);
    EXPECT_TRUE(r.late_history);
    EXPECT_EQ(r.sky.water_clouds, 0.0f);
    EXPECT_EQ(r.sky.valley_fog, 0.0f);
    EXPECT_LT(r.sky.aerosol_scatter_per_m[2], r.sky.aerosol_scatter_per_m[0]);
}

TEST(MundoMars, HistoriaSeparaLasEpocasYEsDeterminista) {
    auto cfg = mars_config();
    cfg.resolution = 4096;
    const auto a = terrain::mars_history(cfg);
    const auto b = terrain::mars_history(cfg);
    ASSERT_FALSE(a.early.empty());
    ASSERT_FALSE(a.late.empty());
    ASSERT_EQ(a.early.size(), b.early.size());
    ASSERT_EQ(a.late.size(), b.late.size());
    for (const auto* history : {&a.early, &a.late}) {
        EXPECT_TRUE(std::is_sorted(history->begin(), history->end(),
            [](const auto& x, const auto& y) { return x.age_ga > y.age_ga; }));
    }
    for (std::size_t i = 0; i < a.early.size(); ++i) {
        EXPECT_GT(a.early[i].age_ga, terrain::kMarsFluvialEndGa);
        EXPECT_EQ(a.early[i].diameter_m, b.early[i].diameter_m);
        EXPECT_EQ(a.early[i].x_m, b.early[i].x_m);
    }
    for (std::size_t i = 0; i < a.late.size(); ++i) {
        EXPECT_LE(a.late[i].age_ga, terrain::kMarsFluvialEndGa);
        EXPECT_EQ(a.late[i].age_ga, b.late[i].age_ga);
        EXPECT_EQ(a.late[i].z_m, b.late[i].z_m);
    }
}

TEST(MundoMars, RelieveSecoSinVidaConArenaYAlbedoFinito) {
    const auto& data = mars_world();
    const auto count = data.height.data().size();
    ASSERT_EQ(data.sand_m.size(), count);
    ASSERT_EQ(data.material.size(), count);
    ASSERT_EQ(data.surface_albedo.size(), static_cast<std::size_t>(data.albedo_res) * data.albedo_res);
    EXPECT_GT(terrain::measure_mars(data).relief_m, 100.0f);
    EXPECT_FALSE(data.strata.layers.empty());
    for (std::size_t i = 0; i < count; ++i) {
        ASSERT_TRUE(std::isfinite(data.height.data()[i]));
        ASSERT_TRUE(std::isnan(data.hydrology.water_level[i]));
        ASSERT_EQ(data.forest_density[i], 0.0f);
        ASSERT_TRUE(std::isfinite(data.sand_m[i]));
        ASSERT_GE(data.sand_m[i], 0.0f);
        ASSERT_TRUE(data.material[i] == terrain::Material::Sand ||
                    data.material[i] == terrain::Material::Gravel ||
                    data.material[i] == terrain::Material::Rock);
    }
    for (float a : data.surface_albedo) {
        ASSERT_TRUE(std::isfinite(a));
        ASSERT_GE(a, 0.08f);
        ASSERT_LE(a, 0.27f);
    }
}

TEST(MundoMars, ElBasaltoALaVistaTieneCuenco) {
    // Llano a la celda del juego (~2.4 m) con solo los impactos posteriores:
    // un cráter que aún enseña basalto oscuro debe conservar su cuenco.
    auto cfg = mars_config();
    cfg.resolution = 1024;
    cfg.size_m = 2500.0f;
    terrain::TerrainData data;
    data.config = cfg;
    data.height = terrain::Heightfield(cfg.resolution, cfg.size_m);
    terrain::apply_mars_late_impacts(data, cfg);
    const auto& hf = data.height;
    const int res = hf.resolution();
    ASSERT_EQ(data.albedo_res, res);
    const float half = 0.5f * hf.size();
    int dark = 0;
    int flat = 0;
    const auto late = terrain::mars_history(cfg).late;
    // El color de un punto es del último impacto que lo cubrió con su cuenco o
    // su manto de eyecta: los cráteres tapados después no cuentan.
    const auto covered_later = [&](std::size_t k) {
        return std::any_of(late.begin() + static_cast<std::ptrdiff_t>(k) + 1, late.end(),
                           [&](const auto& o) {
                               return std::hypot(o.x_m - late[k].x_m, o.z_m - late[k].z_m)
                                    < o.diameter_m + 0.5f * late[k].diameter_m;
                           });
    };
    for (std::size_t k = 0; k < late.size(); ++k) {
        const auto& imp = late[k];
        const float r = 0.5f * imp.diameter_m;
        if (imp.diameter_m < 5.0f * hf.cell_size() || std::abs(imp.x_m) > half - 2.0f * r
            || std::abs(imp.z_m) > half - 2.0f * r) {
            continue;
        }
        const auto cx = static_cast<std::size_t>(std::lround((imp.x_m + half) / hf.cell_size()));
        const auto cz = static_cast<std::size_t>(std::lround((imp.z_m + half) / hf.cell_size()));
        if (data.surface_albedo[cz * static_cast<std::size_t>(res) + cx] > 0.17f || covered_later(k)) {
            continue;
        }
        const float rim = 0.25f * (hf.sample(imp.x_m + r, imp.z_m) + hf.sample(imp.x_m - r, imp.z_m)
                                   + hf.sample(imp.x_m, imp.z_m + r) + hf.sample(imp.x_m, imp.z_m - r));
        ++dark;
        // Un cuenco fresco mide 0.196·D; por debajo de 0.05·D ya no se ve.
        flat += rim - hf.sample(imp.x_m, imp.z_m) < 0.05f * imp.diameter_m ? 1 : 0;
    }
    std::printf("  marte: %d crateres oscuros, %d sin cuenco\n", dark, flat);
    EXPECT_GT(dark, 5);
    EXPECT_LE(flat * 10, dark);
}

// La brecha de un cráter joven reposa a tan 0,65: no es roca de pared, pero un
// escarpe que la supera con holgura sí.
TEST(MundoMars, LaParedDeUnCraterJovenNoEsRoca) {
    constexpr int kSide = 17;
    const auto material_at = [](float tan_slope, bool covered) {
        terrain::TerrainData data;
        data.height = terrain::Heightfield(kSide, 64.0f);
        for (int z = 0; z < kSide; ++z) {
            for (int x = 0; x < kSide; ++x) {
                data.height.at(x, z) = tan_slope * data.height.world_x(x);
            }
        }
        const std::vector<std::uint8_t> breccia(static_cast<std::size_t>(kSide) * kSide,
                                                covered ? 1 : 0);
        terrain::classify_barren_materials(data, {}, breccia);
        return data.material[static_cast<std::size_t>(kSide / 2) * kSide + kSide / 2];
    };
    EXPECT_EQ(material_at(0.85f, true), terrain::Material::Sand);
    EXPECT_EQ(material_at(0.66f, false), terrain::Material::Rock);
    EXPECT_EQ(material_at(1.2f, true), terrain::Material::Rock);
}

TEST(MundoMars, PipelineDeterminista) {
    const auto b = terrain::generate(mars_config());
    EXPECT_EQ(mars_world().height.data(), b.height.data());
    EXPECT_EQ(mars_world().surface_albedo, b.surface_albedo);
    EXPECT_EQ(mars_world().sand_m, b.sand_m);
    EXPECT_EQ(mars_world().material, b.material);
}
