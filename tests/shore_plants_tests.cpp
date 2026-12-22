#include "terrain/biome.h"
#include "terrain/generator.h"
#include "veg/shore_plants.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

// Siembra ligada al agua sobre mundos sintéticos pequeños: una charca en una
// llanura de selva y una playa en rampa con el mar al oeste.

namespace {

using terrain::Biome;
using terrain::GrowthForm;
using terrain::Species;

constexpr int kRes = 161;
constexpr float kSize = 320.0f; // celda de 2 m

std::size_t idx(int x, int z) { return static_cast<std::size_t>(z) * kRes + static_cast<std::size_t>(x); }

terrain::TerrainData flat_world(terrain::WorldKind world, Biome biome, float height) {
    terrain::TerrainData d;
    d.config.world = world;
    d.config.size_m = kSize;
    d.config.resolution = kRes;
    d.config.seed = 7;
    d.height = terrain::Heightfield(kRes, kSize);
    const std::size_t n = d.height.data().size();
    std::fill(d.height.data().begin(), d.height.data().end(), height);
    d.hydrology.water_level.assign(n, std::numeric_limits<float>::quiet_NaN());
    d.hydrology.flow.assign(n, 0.0f);
    d.hydrology.lake.assign(n, 0);
    d.hydrology.whitewater.assign(n, 0);
    d.material.assign(n, terrain::Material::Grass);
    d.biome.assign(n, biome);
    d.forest_density.assign(n, 0.0f);
    d.climate.assign(n, 0.5f);
    d.wave_energy.assign(n, 0.0f);
    return d;
}

// Lámina de 1,5 m de calado en el cuadrado central de 160 m.
terrain::TerrainData pond_world(Biome biome, bool lake) {
    terrain::TerrainData d = flat_world(terrain::WorldKind::Jungle, biome, 100.0f);
    for (int z = 40; z <= 120; ++z) {
        for (int x = 40; x <= 120; ++x) {
            d.height.at(x, z) = 98.3f;
            d.hydrology.water_level[idx(x, z)] = 99.8f;
            d.hydrology.lake[idx(x, z)] = lake ? 1 : 0;
        }
    }
    return d;
}

// Rampa del 5 % que sale del mar en x = 40; toda la tierra baja es arena.
terrain::TerrainData beach_world() {
    terrain::TerrainData d = flat_world(terrain::WorldKind::Island, Biome::TemperateForest, 0.0f);
    d.wind = {1.0f, 0.0f};
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            const float h = 0.1f * static_cast<float>(x - 40);
            d.height.at(x, z) = h;
            d.material[idx(x, z)] = h <= 0.0f   ? terrain::Material::Seabed
                                    : h < 3.0f ? terrain::Material::Sand
                                               : terrain::Material::Grass;
            d.wave_energy[idx(x, z)] = 0.6f;
        }
    }
    return d;
}

} // namespace

TEST(PlantasDeOrilla, LasHojasFlotantesSoloCubrenLagosDeSelva) {
    const terrain::TerrainData d = pond_world(Biome::Rainforest, true);
    const auto sites = veg::floating_plants(d);
    ASSERT_FALSE(sites.empty());
    for (const veg::PlantSite& p : sites) {
        EXPECT_EQ(p.species, Species::TropicalWaterlily);
        EXPECT_FLOAT_EQ(p.position.y, 99.8f); // sobre la lámina, no en el fondo
        // La celda (40..120) es ±80 m: la balsa no pisa la orilla.
        EXPECT_LT(std::abs(p.position.x), 80.0f);
        EXPECT_LT(std::abs(p.position.z), 80.0f);
    }
    // Un cauce con corriente y un lago templado no las tienen.
    EXPECT_TRUE(veg::floating_plants(pond_world(Biome::Rainforest, false)).empty());
    EXPECT_TRUE(veg::floating_plants(pond_world(Biome::TemperateForest, true)).empty());
}

TEST(PlantasDeOrilla, ElCarrizoNoSaleDeLaFranjaDeOrilla) {
    terrain::TerrainData d = pond_world(Biome::Wetland, true);
    // Orilla tendida: una celda de borde a ras de agua alrededor de la charca.
    for (int k = 38; k <= 122; ++k) {
        for (const int e : {38, 39, 121, 122}) {
            d.height.at(k, e) = 99.9f;
            d.height.at(e, k) = 99.9f;
        }
    }
    const terrain::DetailSampler sampler(d);
    const auto sites = veg::reed_beds(d, sampler);
    ASSERT_FALSE(sites.empty());
    for (const veg::PlantSite& p : sites) {
        EXPECT_EQ(p.species, Species::AtlanticReed);
        const float r = std::max(std::abs(p.position.x), std::abs(p.position.z));
        EXPECT_GT(r, 74.0f);
        EXPECT_LT(r, 90.0f);
    }
    // Los rápidos no dejan arraigar.
    std::fill(d.hydrology.whitewater.begin(), d.hydrology.whitewater.end(), std::uint8_t{1});
    EXPECT_TRUE(veg::reed_beds(d, sampler).empty());
}

TEST(PlantasDeOrilla, BarronEnLaDunaYDerivaEnLaPleamar) {
    const terrain::TerrainData d = beach_world();
    const terrain::DetailSampler sampler(d);
    const auto sites = veg::strand_plants(d, sampler);
    std::size_t marram = 0;
    std::size_t drift = 0;
    for (const veg::PlantSite& p : sites) {
        const float h = 0.05f * p.position.x + 0.05f * (0.5f * kSize) - 4.0f;
        if (p.species == Species::AtlanticMarram) {
            ++marram;
            // Por encima de la pleamar y nunca en la hierba.
            EXPECT_GT(h, 0.55f);
            EXPECT_LT(h, 3.1f);
        } else {
            ASSERT_EQ(p.species, Species::AtlanticDriftwood);
            ++drift;
            EXPECT_GT(h, 0.5f);
            EXPECT_LT(h, 2.4f);
        }
    }
    EXPECT_GT(marram, 50u);
    EXPECT_GT(drift, 5u);
}

TEST(PlantasDeOrilla, LaSiembraEsDeterminista) {
    const terrain::TerrainData d = pond_world(Biome::Rainforest, true);
    const auto a = veg::floating_plants(d);
    const auto b = veg::floating_plants(d);
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].position, b[i].position);
        EXPECT_EQ(a[i].yaw, b[i].yaw);
    }
}

TEST(PlantasDeOrilla, ElVientoSalinoCaeTierraAdentroYASotavento) {
    terrain::TerrainData d = beach_world();
    const veg::CoastNiche windward(d);
    EXPECT_GT(windward.at(-70.0f, 0.0f), 0.7f);
    EXPECT_LT(windward.at(150.0f, 0.0f), windward.at(-70.0f, 0.0f));
    d.wind = {-1.0f, 0.0f}; // el viento viene de tierra: la rampa queda al abrigo
    const veg::CoastNiche leeward(d);
    EXPECT_LT(leeward.at(-40.0f, 0.0f), windward.at(-40.0f, 0.0f));
    const veg::CoastNiche inland(pond_world(Biome::Rainforest, true));
    EXPECT_FLOAT_EQ(inland.at(0.0f, 0.0f), 0.0f);
}

TEST(NichosNuevos, CostaClaroYOrillaCambianLaEspecie) {
    const auto weight = [](Biome b, GrowthForm f, const terrain::Niche& n, Species s) {
        const auto w = terrain::species_weights(b, f, n);
        float total = 0.0f;
        for (const float v : w) {
            total += v;
        }
        return w[static_cast<std::size_t>(s)] / std::max(total, 1e-6f);
    };
    terrain::Niche inland;
    inland.continental = 0.12f; // clima oceánico
    terrain::Niche coast = inland;
    coast.coast = 1.0f;
    EXPECT_FLOAT_EQ(weight(Biome::TemperateForest, GrowthForm::Tree, inland, Species::AtlanticWindpine), 0.0f);
    EXPECT_GT(weight(Biome::TemperateForest, GrowthForm::Tree, coast, Species::AtlanticWindpine), 0.5f);
    EXPECT_GT(weight(Biome::TemperateForest, GrowthForm::Shrub, coast, Species::AtlanticGorse),
              weight(Biome::TemperateForest, GrowthForm::Shrub, inland, Species::AtlanticGorse));
    const terrain::Niche shade;
    terrain::Niche gap;
    gap.gap = 1.0f;
    EXPECT_GT(weight(Biome::Rainforest, GrowthForm::Shrub, gap, Species::TropicalHeliconia),
              2.0f * weight(Biome::Rainforest, GrowthForm::Shrub, shade, Species::TropicalHeliconia));
    EXPECT_LT(weight(Biome::Rainforest, GrowthForm::Shrub, gap, Species::TropicalAroid),
              weight(Biome::Rainforest, GrowthForm::Shrub, shade, Species::TropicalAroid));
}

TEST(NichosNuevos, TodaEspecieNuevaTieneBioma) {
    for (auto s = static_cast<std::size_t>(Species::TropicalLiana); s < terrain::kSpeciesCount; ++s) {
        bool used = false;
        for (std::size_t b = 0; b < terrain::kBiomeCount; ++b) {
            for (const auto& w : terrain::biome_traits(static_cast<Biome>(b)).species) {
                used = used || static_cast<std::size_t>(w.species) == s;
            }
        }
        EXPECT_TRUE(used) << terrain::species_info(static_cast<Species>(s)).name;
    }
}
