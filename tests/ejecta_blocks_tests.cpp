#include "veg/ejecta_blocks.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace {

constexpr int kRes = 257;
constexpr float kSizeM = 1024.0f;

terrain::TerrainData plain(terrain::WorldKind world, terrain::Material m) {
    terrain::TerrainData d;
    d.height = terrain::Heightfield(kRes, kSizeM);
    d.config.world = world;
    d.config.resolution = kRes;
    d.config.size_m = kSizeM;
    d.config.seed = 7;
    std::fill(d.height.data().begin(), d.height.data().end(), 100.0f);
    const std::size_t n = d.height.data().size();
    d.material.assign(n, m);
    d.hydrology.water_level.assign(n, std::numeric_limits<float>::quiet_NaN());
    d.hydrology.flow.assign(n, 0.0f);
    d.forest_density.assign(n, 0.0f);
    d.climate.assign(n, 0.5f);
    return d;
}

std::size_t count(terrain::WorldKind world, terrain::Material m) {
    const terrain::TerrainData d = plain(world, m);
    return veg::ejecta_blocks(d, terrain::DetailSampler(d)).size();
}

} // namespace

TEST(BloquesDeImpacto, SoloEnElMundoAridoSinVida) {
    EXPECT_GT(count(terrain::WorldKind::Mars, terrain::Material::Sand), 0u);
    // Los peñascos sueltos se quitaron de praderas, montañas y desiertos.
    EXPECT_EQ(count(terrain::WorldKind::Island, terrain::Material::Gravel), 0u);
    EXPECT_EQ(count(terrain::WorldKind::Dunes, terrain::Material::Gravel), 0u);
    EXPECT_EQ(count(terrain::WorldKind::Moon, terrain::Material::Sand), 0u);
}

TEST(BloquesDeImpacto, LaBrechaLlevaMasYMandanLosPequenos) {
    const terrain::TerrainData d = plain(terrain::WorldKind::Mars, terrain::Material::Gravel);
    const terrain::DetailSampler sampler(d);
    const auto sites = veg::ejecta_blocks(d, sampler);
    ASSERT_FALSE(sites.empty());
    EXPECT_GT(sites.size(), 4u * count(terrain::WorldKind::Mars, terrain::Material::Sand));
    // Con N(s) ~ s^-2, el primer doble de la escala mínima reúne unas tres cuartas partes.
    const auto smallest = std::min_element(
        sites.begin(), sites.end(),
        [](const veg::BlockSite& a, const veg::BlockSite& b) { return a.scale < b.scale; });
    const auto small = std::count_if(
        sites.begin(), sites.end(),
        [limit = 2.0f * smallest->scale](const veg::BlockSite& s) { return s.scale < limit; });
    EXPECT_GT(small, static_cast<std::ptrdiff_t>(sites.size() * 6 / 10));
    for (const veg::BlockSite& s : sites) {
        ASSERT_LT(s.position.y, sampler.height(s.position.x, s.position.z)) << "bloque flotando";
    }
    const auto again = veg::ejecta_blocks(d, sampler);
    ASSERT_EQ(again.size(), sites.size());
    EXPECT_EQ(again.back().position, sites.back().position);
}

TEST(BloquesDeImpacto, NingunoSeQuedaEnUnaPared) {
    terrain::TerrainData d = plain(terrain::WorldKind::Mars, terrain::Material::Gravel);
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            d.height.data()[static_cast<std::size_t>(z) * kRes + x] = 4.0f * static_cast<float>(x);
        }
    }
    EXPECT_TRUE(veg::ejecta_blocks(d, terrain::DetailSampler(d)).empty());
}
