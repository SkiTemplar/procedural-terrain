#include "terrain/generator.h"
#include "terrain/preset.h"
#include "terrain/world_recipe.h"
#include "terrain/worlds/jungle.h"
#include <gtest/gtest.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

TEST(MundoJungle, EsUnRecorteSinOceano) {
    const auto r = terrain::recipe_for(terrain::WorldKind::Jungle);
    EXPECT_FALSE(r.has_ocean);
    EXPECT_TRUE(r.exterior_inflow);
    EXPECT_FALSE(r.crag_terraces);
}

TEST(MundoJungle, DrenajeConservaCuencaYNoTieneCiclos) {
    constexpr int res = 9;
    const terrain::floodplain::Grid grid{res, 1.0f, {0.0f, 0.0f}};
    std::vector<float> z(res * res, 10.0f);
    // A low off-axis basin previously created a cycle when the channel was
    // imposed after flooding from the outlet alone.
    z[4 * res + 4] = -10.0f;
    const std::vector<glm::vec2> axis{{0,4},{3,4},{3,2},{6,2},{6,4},{8,4}};
    const auto d = terrain::river_drainage(z, res, grid, axis, 1000.0f);
    const std::size_t outlet = 4 * res + 8;
    EXPECT_EQ(d.receiver[outlet], outlet);
    EXPECT_NEAR(d.area_m2[outlet], 1081.0f, 0.01f);
    for (std::size_t i = 0; i < z.size(); ++i) {
        std::size_t node = i;
        std::size_t steps = 0;
        while (d.receiver[node] != node && steps++ < z.size()) node = d.receiver[node];
        EXPECT_LT(steps, z.size());
        EXPECT_EQ(node, outlet);
    }
}

TEST(MundoJungle, EjeVacioDrenaLocalmente) {
    const terrain::floodplain::Grid grid{3, 2.0f, {0.0f,0.0f}};
    const auto d = terrain::river_drainage(std::vector<float>(9, 0), 3, grid, {}, 1000);
    for (std::size_t i = 0; i < 9; ++i) {
        EXPECT_EQ(d.receiver[i], i);
        EXPECT_EQ(d.area_m2[i], 4);
    }
}

TEST(MundoJungle, CortaDeCuelloConservaMeandroAbandonado) {
    std::vector<glm::vec2> axis{{0,0},{100,0},{200,100},{200,300},{100,300},{105,10},{400,0}};
    terrain::meander::Params p;
    p.cutoff_distance_m = 30;
    p.cutoff_min_arc_m = 400;
    const float before = terrain::meander::arc_length(axis);
    const auto cuts = terrain::meander::neck_cutoffs(axis,p,12.0f);
    ASSERT_FALSE(cuts.empty());
    EXPECT_EQ(cuts.front().time_yr, 12.0f);
    EXPECT_GT(cuts.front().loop.size(), 3u);
    EXPECT_LT(terrain::meander::arc_length(axis), before);
}

TEST(MundoJungle, GeneraLlanuraFinitaConAporteExterior) {
    const auto preset = terrain::load_preset(std::string(PT_PRESET_DIR) + "/selva.json");
    ASSERT_TRUE(preset.has_value());
    auto cfg = preset->config;
    cfg.resolution = 256;
    cfg.erosion_droplets = 1000;
    const auto data = terrain::generate(cfg);
    ASSERT_FALSE(data.inflow_m2.empty());
    EXPECT_GT(*std::max_element(data.inflow_m2.begin(),data.inflow_m2.end()), 1e9f);
    for (int z = 0; z < cfg.resolution; ++z)
        for (int x = 0; x < cfg.resolution; ++x)
            EXPECT_TRUE(std::isfinite(data.height.at(x,z)));
}
