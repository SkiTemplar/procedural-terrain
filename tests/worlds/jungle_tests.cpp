#include "terrain/ecology_fields.h"
#include "terrain/floodplain_streams.h"
#include "terrain/generator.h"
#include "terrain/lem.h"
#include "terrain/preset.h"
#include "terrain/world_recipe.h"
#include "terrain/worlds/jungle.h"
#include <glm/geometric.hpp>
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

namespace {

constexpr float kPi = 3.14159265f;

// Llanura de prueba: 1,8 km a 10 m por celda, sin pendiente apreciable.
terrain::floodplain::Grid plain_grid() {
    return {181, 10.0f, {-900.0f, -900.0f}};
}

terrain::meander::Params plain_river() {
    terrain::meander::Params mp;
    mp.width_m = 120.0f;
    mp.decay_length_m = 180.0f;
    mp.cutoff_distance_m = 144.0f;
    mp.cutoff_min_arc_m = 600.0f;
    mp.node_spacing_m = 50.0f;
    mp.migration_m_yr = 6.0f;
    mp.dt_yr = 2.0f;
    return mp;
}

terrain::floodplain::Result plain_history(const std::vector<glm::vec2>& axis, float years) {
    const auto grid = plain_grid();
    terrain::floodplain::Valley valley;
    valley.bankfull_at_inlet_m = 15.0f;
    valley.slope = 0.0f;
    terrain::floodplain::Params p;
    p.spinup_yr = 0.0f;
    p.duration_yr = years;
    p.record_interval_yr = 2.0f;
    p.trench_depth_m = 3.5f;
    p.thalweg_depth_m = 4.5f;
    p.bar_below_bankfull_m = 1.0f;
    p.overbank_rate_per_yr = 1.0f / 200.0f;
    p.overbank_far_fraction = 0.3f;
    terrain::meander::Channel ch;
    ch.axis = axis;
    terrain::meander::resample(ch.axis, plain_river().node_spacing_m);
    const std::size_t n = static_cast<std::size_t>(grid.res) * static_cast<std::size_t>(grid.res);
    return terrain::floodplain::simulate(
        grid, std::vector<float>(n, valley.bankfull_at_inlet_m + p.flood_stage_m), valley, p, ch,
        plain_river(), {}, {});
}

float bicubic_at(const std::vector<float>& field, glm::vec2 p) {
    const auto g = plain_grid();
    const glm::vec2 q = (p - g.origin) / g.cell_m;
    return terrain::sample_bicubic(field, g.res, q.x, q.y);
}

// Distancia al centro a la que el relieve cruza `level` por fuera, por rumbo.
std::vector<float> outer_shore(const std::vector<float>& z, glm::vec2 center, float from_m,
                               float level) {
    std::vector<float> radius;
    for (float a = 0.0f; a <= kPi; a += 0.01f) {
        const glm::vec2 dir{std::cos(a), std::sin(a)};
        float r = from_m;
        while (r < 2.0f * from_m && bicubic_at(z, center + dir * r) < level) {
            r += 0.25f;
        }
        radius.push_back(r);
    }
    return radius;
}

// Desviación cuadrática media de la serie frente a su media móvil.
float roughness(const std::vector<float>& v, int half) {
    double sum = 0.0;
    int count = 0;
    for (int i = half; i + half < static_cast<int>(v.size()); ++i) {
        double mean = 0.0;
        for (int k = -half; k <= half; ++k) {
            mean += v[static_cast<std::size_t>(i + k)];
        }
        const double d = v[static_cast<std::size_t>(i)] - mean / (2 * half + 1);
        sum += d * d;
        ++count;
    }
    return static_cast<float>(std::sqrt(sum / std::max(count, 1)));
}

} // namespace

// Un lazo casi cerrado se corta y queda abandonado: la orilla del lago es una
// curva, no los dientes de la rejilla en la que se simula.
TEST(MundoJungle, OrillaDelMeandroAbandonadoNoTieneDientesDeRejilla) {
    constexpr float kLoopM = 330.0f;
    std::vector<glm::vec2> axis{{-880.0f, -420.0f}, {-400.0f, -400.0f}};
    for (float a = 1.45f * kPi; a >= -0.45f * kPi; a -= 0.1f) {
        axis.push_back(kLoopM * glm::vec2{std::cos(a), std::sin(a)});
    }
    axis.push_back({400.0f, -400.0f});
    axis.push_back({880.0f, -420.0f});
    const auto h = plain_history(axis, 20.0f);
    ASSERT_FALSE(h.oxbows.empty());
    for (const float level : {13.5f, 15.0f, 16.0f}) {
        const auto shore = outer_shore(h.z, {0.0f, 0.0f}, kLoopM, level);
        EXPECT_LT(roughness(shore, 12), 0.7f) << "cota " << level;
    }
}

// La migración es caótica: si la forma fina de la orilla (talud, crestas,
// lagos) alimentara la dinámica, cualquier retoque del relieve reescribiría el
// trazado aprobado. Eje de un río que socava una terraza, con los valores de
// antes de separar ambas cosas.
TEST(MundoJungle, TrazadoDelRioNoDependeDeLaFormaDeLaOrilla) {
    constexpr int res = 257;
    const terrain::floodplain::Grid grid{res, 12.0f, {-1536.0f, -1536.0f}};
    terrain::floodplain::Valley valley;
    valley.inlet = {-1536.0f, 0.0f};
    valley.bankfull_at_inlet_m = 15.0f;
    std::vector<float> z(static_cast<std::size_t>(res) * res);
    for (std::size_t i = 0; i < z.size(); ++i) {
        const glm::vec2 p = grid.origin + grid.cell_m * glm::vec2{static_cast<float>(i % res),
                                                                  static_cast<float>(i / res)};
        z[i] = valley.bankfull(p) - 3.0f + 20.0f * std::clamp((p.y - 100.0f) / 200.0f, 0.0f, 1.0f);
    }
    terrain::floodplain::Params p;
    p.spinup_yr = 0.0f;
    p.duration_yr = 1500.0f;
    p.record_interval_yr = 2.0f;
    p.trench_depth_m = 3.5f;
    p.thalweg_depth_m = 4.5f;
    p.bar_below_bankfull_m = 1.0f;
    p.overbank_rate_per_yr = 1.0f / 200.0f;
    p.overbank_far_fraction = 0.3f;
    terrain::meander::Params mp;
    mp.width_m = 120.0f;
    mp.decay_length_m = 180.0f;
    mp.cutoff_distance_m = 144.0f;
    mp.cutoff_min_arc_m = 600.0f;
    mp.node_spacing_m = 50.0f;
    mp.migration_m_yr = 6.0f;
    mp.dt_yr = 2.0f;
    terrain::meander::Channel ch;
    for (float x = -2000.0f; x <= 2000.0f; x += 50.0f) {
        ch.axis.push_back({x, 60.0f * std::sin(x / 210.0f)});
    }
    const auto h = terrain::floodplain::simulate(grid, z, valley, p, ch, mp, {}, {});
    glm::vec2 sum{0.0f};
    for (const glm::vec2 a : h.axis) {
        sum += a;
    }
    const glm::vec2 mean = sum / static_cast<float>(h.axis.size());
    EXPECT_EQ(h.oxbows.size(), 21u);
    EXPECT_NEAR(terrain::meander::arc_length(h.axis), 4872.41f, 0.5f);
    EXPECT_NEAR(mean.x, 296.513f, 0.05f);
    EXPECT_NEAR(mean.y, -489.944f, 0.05f);
}

// En una curva activa la orilla cóncava es llanura vieja cortada, con su
// vegetación hasta el borde; la arena joven solo está en la barra de punta.
TEST(MundoJungle, ArenaSoloEnLaOrillaConvexa) {
    constexpr float kYears = 60.0f;
    constexpr float kYoungYr = 10.0f;
    constexpr float kWaterM = 12.5f;  // lámina de aguas medias
    std::vector<glm::vec2> axis;
    for (float x = -880.0f; x <= 880.0f; x += 20.0f) {
        axis.push_back({x, 260.0f * std::cos(2.0f * kPi * x / 880.0f)});
    }
    const auto h = plain_history(axis, kYears);
    std::vector<float> age(h.born_yr.size());
    std::transform(h.born_yr.begin(), h.born_yr.end(), age.begin(),
                   [&](float b) { return b < 0.0f ? 3000.0f : h.end_yr - b; });
    const auto rate = terrain::meander::migration_rate(h.axis, plain_river());
    int dry[2] = {};
    int young[2] = {};
    for (std::size_t i = 6; i + 6 < h.axis.size(); ++i) {
        if (std::abs(rate[i]) < 0.2f) {
            continue;
        }
        const glm::vec2 t = glm::normalize(h.axis[i + 1] - h.axis[i - 1]);
        const glm::vec2 outer = (rate[i] > 0.0f ? 1.0f : -1.0f) * glm::vec2{t.y, -t.x};
        for (int side = 0; side < 2; ++side) {  // 0 = cóncava, 1 = convexa
            for (float d = 30.0f; d <= 75.0f; d += 1.0f) {
                const glm::vec2 p = h.axis[i] + (side == 0 ? d : -d) * outer;
                if (bicubic_at(h.z, p) > kWaterM) {
                    ++dry[side];
                    const glm::vec2 q = (p - plain_grid().origin) / plain_grid().cell_m;
                    young[side] += terrain::eco_detail::bilinear(age, plain_grid().res, q.x, q.y) < kYoungYr;
                }
            }
        }
    }
    ASSERT_GT(dry[0], 100);
    ASSERT_GT(dry[1], 100);
    const float concave = static_cast<float>(young[0]) / static_cast<float>(dry[0]);
    const float convex = static_cast<float>(young[1]) / static_cast<float>(dry[1]);
    EXPECT_LT(concave, 0.01f);
    EXPECT_GT(convex, 0.5f);
}

namespace {

// Fracción de la longitud de arroyo que va en tramos rectos de la rejilla:
// ventanas de `kRun` pasos del camino de drenaje que no se separan más de una
// celda de una cuerda en una de las ocho direcciones D8.
float grid_aligned_fraction(const terrain::JungleDrainage& d, int res, float min_area_m2,
                            float river_area_m2) {
    constexpr int kRun = 14;
    int total = 0;
    int straight = 0;
    const auto cell = [res](std::uint32_t i) {
        return glm::vec2{static_cast<float>(i % static_cast<std::uint32_t>(res)),
                         static_cast<float>(i / static_cast<std::uint32_t>(res))};
    };
    for (std::uint32_t i = 0; i < d.receiver.size(); ++i) {
        if (d.area_m2[i] < min_area_m2 || d.area_m2[i] >= river_area_m2) {
            continue;
        }
        std::vector<glm::vec2> run{cell(i)};
        for (std::uint32_t c = i; run.size() <= kRun && d.receiver[c] != c;) {
            c = d.receiver[c];
            if (d.area_m2[c] >= river_area_m2) {
                break;
            }
            run.push_back(cell(c));
        }
        if (run.size() <= kRun) {
            continue;
        }
        ++total;
        for (int k = 0; k < 4; ++k) {
            const float a = 0.25f * kPi * static_cast<float>(k);
            const glm::vec2 normal{-std::sin(a), std::cos(a)};
            straight += std::all_of(run.begin(), run.end(), [&](glm::vec2 p) {
                return std::abs(glm::dot(p - run.front(), normal)) <= 1.01f;
            });
        }
    }
    return total > 0 ? static_cast<float>(straight) / static_cast<float>(total) : 1.0f;
}

} // namespace

// Un llano que drena hacia el río: las rutas D8 son rectas de la rejilla. El
// arroyo que migra y talla su lecho deja una red que serpentea.
TEST(MundoJungle, ArroyosDeLaLlanuraNoSiguenLaRejilla) {
    constexpr int res = 257;
    constexpr float kRiverM2 = 1.0e9f;
    const terrain::floodplain::Grid grid{res, 10.0f, {0.0f, 0.0f}};
    std::vector<float> z(static_cast<std::size_t>(res) * res);
    for (int j = 0; j < res; ++j) {
        for (int i = 0; i < res; ++i) {
            // Pie de terraza: vaguada tendida en diagonal hacia el río (z = 0).
            const float across = std::abs(static_cast<float>(i - j)) * 10.0f;
            z[static_cast<std::size_t>(j) * res + i] = 10.0f + 0.004f * static_cast<float>(j)
                                                     + 0.002f * across;
        }
    }
    std::vector<glm::vec2> river;
    for (float x = 0.0f; x <= 2560.0f; x += 50.0f) {
        river.push_back({x, 0.0f});
    }
    terrain::floodplain::StreamParams p;
    p.min_area_m2 = 1.0e5f;
    p.river_half_width_m = 30.0f;
    const terrain::Noise noise(7);
    const terrain::meander::BankDisturbance disturb = [&noise](glm::vec2 q, float t) {
        return 0.4f * noise.fbm({q.x / 150.0f, t / 60.0f, q.y / 150.0f}, 1);
    };
    const auto before = terrain::river_drainage(z, res, grid, river, kRiverM2);
    const auto carve = [&] {
        return terrain::floodplain::carve_streams(
            grid, z, {before.receiver, before.area_m2, before.filled_m}, river, p, {}, disturb);
    };
    const auto carved = carve();
    EXPECT_EQ(carved, carve()) << "no determinista";
    const auto after = terrain::river_drainage(carved, res, grid, river, kRiverM2);
    const float f0 = grid_aligned_fraction(before, res, p.min_area_m2, kRiverM2);
    const float f1 = grid_aligned_fraction(after, res, p.min_area_m2, kRiverM2);
    EXPECT_GT(f0, 0.5f);
    EXPECT_LT(f1, 0.1f);
}
