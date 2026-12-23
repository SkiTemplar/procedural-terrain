#include "terrain/valley_fog.h"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>

namespace {

constexpr int kRes = 129;
constexpr float kSizeM = 4000.0f;

// Valle en V a lo largo de z: fondo en x = 0 y 300 m de desnivel en los bordes.
terrain::TerrainData make_valley(terrain::WorldKind world, bool with_river) {
    terrain::TerrainData data;
    data.config.world = world;
    data.config.size_m = kSizeM;
    data.config.sea_level = -1000.0f;
    data.height = terrain::Heightfield(kRes, kSizeM);
    data.hydrology.water_level.assign(static_cast<std::size_t>(kRes) * kRes,
                                      std::numeric_limits<float>::quiet_NaN());
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            const float h = std::abs(data.height.world_x(x)) * 0.15f;
            data.height.at(x, z) = h;
            if (with_river && std::abs(x - kRes / 2) <= 1) {
                data.hydrology.water_level[static_cast<std::size_t>(z) * kRes
                                           + static_cast<std::size_t>(x)] = h + 1.0f;
            }
        }
    }
    data.precip_res = 2;
    data.dryness.assign(4, 0.5f);
    return data;
}

std::size_t cell(const terrain::ValleyFogField& f, int x, int z) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(f.res)
         + static_cast<std::size_t>(x);
}

} // namespace

TEST(BrumaDeValle, LasLaderasQuedanPorEncimaDelRemanso) {
    const auto data = make_valley(terrain::WorldKind::MountainRange, true);
    const auto fog = terrain::compute_valley_fog(data, 65);
    ASSERT_EQ(fog.res, 65);
    const float at_bottom = data.height.sample(0.0f, 0.0f) - fog.floor_m[cell(fog, 32, 32)];
    const float on_slope =
        data.height.sample(kSizeM * 0.25f, 0.0f) - fog.floor_m[cell(fog, 48, 32)];
    EXPECT_LT(at_bottom, 5.0f);
    EXPECT_GT(on_slope, 25.0f);
}

TEST(BrumaDeValle, ElRioHumedeceSuEntorno) {
    const auto wet = terrain::compute_valley_fog(
        make_valley(terrain::WorldKind::MountainRange, true), 65);
    const auto dry = terrain::compute_valley_fog(
        make_valley(terrain::WorldKind::MountainRange, false), 65);
    EXPECT_GT(wet.amount[cell(wet, 32, 32)], dry.amount[cell(dry, 32, 32)] + 0.1f);
    EXPECT_NEAR(wet.amount[cell(wet, 0, 32)], dry.amount[cell(dry, 0, 32)], 1e-3f);
    for (const float a : wet.amount) {
        EXPECT_GE(a, 0.0f);
        EXPECT_LE(a, 1.0f);
    }
}

TEST(BrumaDeValle, SinAguaOSinAireNoHayBruma) {
    EXPECT_EQ(terrain::compute_valley_fog(make_valley(terrain::WorldKind::Moon, false)).res, 0);
    EXPECT_EQ(terrain::compute_valley_fog(make_valley(terrain::WorldKind::Mars, false)).res, 0);
}
