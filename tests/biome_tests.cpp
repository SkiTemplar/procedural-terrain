// Biomas (T7): la función pura clima → bioma en los puntos canónicos del
// diagrama de Whittaker, y el campo de bioma que sale del clima simulado de
// cada mundo (isla, cordillera, cañón).

#include "terrain/biome.h"
#include "terrain/biome_field.h"
#include "terrain/generator.h"
#include "terrain/preset.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#ifndef PT_PRESET_DIR
#error "biome_tests necesita PT_PRESET_DIR (CMakeLists.txt)"
#endif

namespace {

using terrain::Biome;

Biome whittaker(float mean_c, float precip_mm, float range_c = 15.0f) {
    return terrain::classify_biome(terrain::biome_climate_from_mean(mean_c, precip_mm, range_c));
}

terrain::TerrainConfig preset_config(const char* file, int resolution, int droplets) {
    const auto preset = terrain::load_preset(std::string(PT_PRESET_DIR) + "/" + file);
    terrain::TerrainConfig cfg = preset ? preset->config : terrain::TerrainConfig{};
    cfg.resolution = resolution;
    cfg.erosion_droplets = droplets;
    return cfg;
}

bool is_land(const terrain::TerrainData& d, std::size_t i) {
    const float h = d.height.data()[i];
    const float wl = d.hydrology.water_level[i];
    return h > d.config.sea_level && (std::isnan(wl) || wl <= h + 0.05f);
}

} // namespace

TEST(Bioma, PuntosCanonicosDeWhittaker) {
    EXPECT_EQ(whittaker(25.0f, 3000.0f, 6.0f), Biome::Rainforest);
    EXPECT_EQ(whittaker(20.0f, 150.0f), Biome::Desert);
    EXPECT_EQ(whittaker(-8.0f, 300.0f), Biome::Tundra);
    EXPECT_EQ(whittaker(8.0f, 1000.0f), Biome::TemperateForest);
    EXPECT_EQ(whittaker(26.0f, 700.0f, 6.0f), Biome::Savanna);
    EXPECT_EQ(whittaker(26.0f, 1500.0f, 6.0f), Biome::TropicalDry);
    EXPECT_EQ(whittaker(-2.0f, 600.0f, 30.0f), Biome::Boreal);
    EXPECT_EQ(whittaker(14.0f, 450.0f, 12.0f), Biome::Mediterranean);
    EXPECT_EQ(whittaker(9.0f, 250.0f, 28.0f), Biome::Steppe);
}

TEST(Bioma, ElHumedalDependeDelEncharcamiento) {
    const auto c = terrain::biome_climate_from_mean(8.0f, 1000.0f, 15.0f);
    EXPECT_EQ(terrain::classify_site(c, 0.0f), Biome::TemperateForest);
    EXPECT_EQ(terrain::classify_site(c, 0.9f), Biome::Wetland);
}

TEST(Bioma, MasFrioNuncaDaMasArbol) {
    // A igual lluvia, el dosel máximo no crece al subir de piso: del bosque
    // templado a la tundra solo baja o se mantiene.
    float prev = 2.0f;
    for (float t = 14.0f; t >= -10.0f; t -= 1.0f) {
        const Biome b = whittaker(t, 1200.0f);
        const float cap = terrain::canopy_cap(b, 0.0f, 1.0e6f);
        EXPECT_LE(cap, prev + 1e-6f) << "t=" << t;
        prev = cap;
    }
}

TEST(Bioma, LasEspeciesSeEligenPorNichoYSonDeterministas) {
    terrain::Niche riparian;
    riparian.riparian = 1.0f;
    const terrain::Niche dry;
    // En la estepa, el álamo solo entra con el freático del cauce.
    const auto w_dry = terrain::species_weights(Biome::Steppe, terrain::GrowthForm::Tree, dry);
    const auto w_river =
        terrain::species_weights(Biome::Steppe, terrain::GrowthForm::Tree, riparian);
    const auto cw = static_cast<std::size_t>(terrain::Species::BroadleafCottonwood);
    EXPECT_FLOAT_EQ(w_dry[cw], 0.0f);
    EXPECT_GT(w_river[cw], 0.0f);
    for (const float u : {0.0f, 0.3f, 0.7f, 0.999f}) {
        EXPECT_EQ(terrain::pick_species(Biome::Boreal, terrain::GrowthForm::Tree, dry, u),
                  terrain::pick_species(Biome::Boreal, terrain::GrowthForm::Tree, dry, u));
    }
    // Nombres estables: ida y vuelta de todas las especies.
    for (std::size_t s = 0; s < terrain::kSpeciesCount; ++s) {
        const auto sp = static_cast<terrain::Species>(s);
        EXPECT_EQ(terrain::parse_species(terrain::species_info(sp).name), sp);
    }
}

// Un claro de selva lo cierra el regenerado en pocos años; el de un bosque
// templado sigue de pradera. El suelo lleva el mismo dato que los árboles.
TEST(Bioma, ElClaroDeSelvaLoCierraElRegenerado) {
    EXPECT_FLOAT_EQ(terrain::gap_regrowth(Biome::TemperateForest), 0.0f);
    EXPECT_FLOAT_EQ(terrain::gap_regrowth(Biome::Boreal), 0.0f);
    EXPECT_GT(terrain::gap_regrowth(Biome::Rainforest), 0.7f);
    EXPECT_LE(terrain::gap_regrowth(Biome::Rainforest), 1.0f);
    EXPECT_FLOAT_EQ(terrain::ground_look(Biome::Rainforest).gap_regrowth,
                    terrain::gap_regrowth(Biome::Rainforest));
}

TEST(Bioma, LaSucesionPrimariaCierraElDoselConLaEdad) {
    const float young = terrain::canopy_cap(Biome::TemperateForest, 0.0f, 10.0f);
    const float old = terrain::canopy_cap(Biome::TemperateForest, 0.0f, 1.0e6f);
    EXPECT_LT(young, 0.1f);
    EXPECT_FLOAT_EQ(old, 1.0f);
}

TEST(Bioma, LaIslaSigueSiendoPraderaYConiferas) {
    terrain::TerrainConfig cfg;
    cfg.seed = 20260709;
    cfg.resolution = 256;
    cfg.size_m = 10000.0f;
    cfg.erosion_droplets = 5000;
    const auto data = terrain::generate(cfg);
    ASSERT_EQ(data.biome.size(), data.material.size());
    const terrain::BiomeReport r = terrain::biome_report(data);
    const auto pct = [&](Biome b) { return r.land_pct[static_cast<std::size_t>(b)]; };
    // El clima atlántico de la isla cae en el bosque templado, el boreal y la
    // tundra de altura; el resto de biomas no aparece.
    const double home = pct(Biome::TemperateForest) + pct(Biome::Boreal) + pct(Biome::Tundra)
                      + pct(Biome::Wetland);
    EXPECT_GT(home, 97.0);
    EXPECT_GT(r.canopy_mean_land, 0.15);
}

TEST(Bioma, LaCordilleraTienePisosAltitudinales) {
    const auto data = terrain::generate(preset_config("cordillera.json", 256, 8000));
    ASSERT_EQ(data.biome.size(), data.material.size());
    // Altura media por bioma sobre tierra: la tundra va más arriba que el
    // bosque boreal y este más arriba que el templado.
    std::array<double, terrain::kBiomeCount> sum{};
    std::array<std::size_t, terrain::kBiomeCount> n{};
    std::size_t snow = 0;
    for (std::size_t i = 0; i < data.biome.size(); ++i) {
        if (!is_land(data, i)) {
            continue;
        }
        const auto b = static_cast<std::size_t>(data.biome[i]);
        sum[b] += data.height.data()[i];
        ++n[b];
        snow += data.material[i] == terrain::Material::Snow ? 1 : 0;
    }
    const auto mean = [&](Biome b) {
        const auto k = static_cast<std::size_t>(b);
        return n[k] > 0 ? sum[k] / static_cast<double>(n[k]) : -1.0;
    };
    const auto cnt = [&](Biome b) { return n[static_cast<std::size_t>(b)]; };
    ASSERT_GT(cnt(Biome::Tundra), 0u);
    ASSERT_GT(cnt(Biome::Boreal) + cnt(Biome::TemperateForest), 0u);
    EXPECT_GT(snow, 0u);
    if (cnt(Biome::Boreal) > 0) {
        EXPECT_GT(mean(Biome::Tundra), mean(Biome::Boreal));
    }
    if (cnt(Biome::TemperateForest) > 0 && cnt(Biome::Boreal) > 0) {
        EXPECT_GT(mean(Biome::Boreal), mean(Biome::TemperateForest));
    }
}

TEST(Bioma, ElCanonAridoNoTienePinarDenso) {
    const auto data = terrain::generate(preset_config("canon.json", 1024, 25000));
    ASSERT_EQ(data.biome.size(), data.material.size());
    const terrain::BiomeReport r = terrain::biome_report(data);
    EXPECT_LT(r.canopy_mean_land, 0.10);
    const std::vector<float> riparian = terrain::riparian_niche(data);
    std::size_t dry_land = 0;
    std::size_t dry_dense = 0;
    for (std::size_t i = 0; i < data.biome.size(); ++i) {
        if (!is_land(data, i) || riparian[i] > 0.0f) {
            continue;
        }
        ++dry_land;
        dry_dense += data.forest_density[i] > 0.5f ? 1 : 0;
    }
    EXPECT_LT(static_cast<double>(dry_dense) / static_cast<double>(std::max<std::size_t>(dry_land, 1)),
              0.005);
    // Ribera: el bosque de galería pone más dosel junto al río que lejos.
    double near_sum = 0.0;
    double far_sum = 0.0;
    std::size_t near_n = 0;
    std::size_t far_n = 0;
    for (std::size_t i = 0; i < data.biome.size(); ++i) {
        if (!is_land(data, i)) {
            continue;
        }
        if (riparian[i] > 0.8f) {
            near_sum += data.forest_density[i];
            ++near_n;
        } else if (riparian[i] == 0.0f) {
            far_sum += data.forest_density[i];
            ++far_n;
        }
    }
    ASSERT_GT(near_n, 0u);
    ASSERT_GT(far_n, 0u);
    EXPECT_GT(near_sum / static_cast<double>(near_n), far_sum / static_cast<double>(far_n));
}

TEST(Bioma, DeterministaPorSeed) {
    const auto cfg = preset_config("cordillera.json", 128, 2000);
    const auto a = terrain::generate(cfg);
    const auto b = terrain::generate(cfg);
    EXPECT_EQ(a.biome, b.biome);
    EXPECT_EQ(a.forest_density, b.forest_density);
}

TEST(Biomas, ElMatorralDelSueloSoloCubreLosBiomasSecosYLlegaAlCampo) {
    EXPECT_GT(terrain::scrub_cover(Biome::Steppe), 0.0f);
    EXPECT_GT(terrain::scrub_cover(Biome::Woodland), 0.0f);
    EXPECT_FLOAT_EQ(terrain::scrub_cover(Biome::TemperateForest), 0.0f);

    terrain::TerrainData data{.height = terrain::Heightfield(16, 1600.0f)};
    data.biome.assign(data.height.data().size(), Biome::Steppe);
    EXPECT_NEAR(terrain::ground_look_at(data, 0.0f, 0.0f).scrub_cover,
                terrain::scrub_cover(Biome::Steppe), 1e-5f);
}
