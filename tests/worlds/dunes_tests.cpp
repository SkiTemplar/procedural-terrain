// Contrato del mundo «dunas»: mar de arena por transporte eólico (autómata de
// Werner sobre un sustrato rocoso) y del motor eólico por separado.

#include "terrain/aeolian.h"
#include "terrain/generator.h"
#include "terrain/preset.h"
#include "terrain/world_recipe.h"
#include "terrain/worlds/dunes.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <vector>

namespace {

namespace ae = terrain::aeolian;

constexpr int kRes = 128;
constexpr float kCell = 10.0f;

// Manto de arena casi uniforme (±10 % por celda) de `mean_m` metros.
std::vector<std::int32_t> sheet(int res, float mean_m, float unit_m) {
    std::vector<std::int32_t> s(static_cast<std::size_t>(res) * static_cast<std::size_t>(res));
    std::uint32_t h = 12345u;
    for (auto& v : s) {
        h = h * 1664525u + 1013904223u;
        const float jitter = 0.9f + 0.2f * static_cast<float>(h >> 8u) / 16777216.0f;
        v = static_cast<std::int32_t>(std::lround(mean_m * jitter / unit_m));
    }
    return s;
}

ae::WernerParams engine_params(int steps) {
    ae::WernerParams p;
    p.res = kRes;
    p.cell_m = kCell;
    p.hop_m = 30.0f;
    p.p_sand = 0.2f;
    p.p_bare = 0.1f;
    p.steps = steps;
    p.seed = 99u;
    p.modes = {ae::WindMode{1.0f, 0.0f, 1.0f}};
    return p;
}

std::int64_t total(const std::vector<std::int32_t>& s) {
    return std::accumulate(s.begin(), s.end(), std::int64_t{0});
}

std::vector<float> to_metres(const std::vector<std::int32_t>& s, float unit_m) {
    std::vector<float> m(s.size());
    std::transform(s.begin(), s.end(), m.begin(),
                   [unit_m](std::int32_t v) { return unit_m * static_cast<float>(v); });
    return m;
}

// Erg pequeño (4 km, autómata de ~460²) con el régimen del preset: en un
// toro menor las dunas crecen hasta el tamaño del dominio.
terrain::TerrainConfig erg_config() {
    terrain::TerrainConfig cfg;
    cfg.world = terrain::WorldKind::Dunes;
    cfg.seed = 11;
    cfg.resolution = 512;
    cfg.size_m = 4000.0f;
    cfg.base_altitude_m = 350.0f;
    cfg.mountain_height_m = 40.0f;
    cfg.snow_line_m = 9000.0f;
    cfg.treeline_m = 4000.0f;
    cfg.mean_precip_mm = 25.0f;
    cfg.wind_dir_deg = 260.0f; // régimen del preset
    cfg.wind2_dir_deg = 330.0f;
    cfg.wind2_weight = 0.25f;
    cfg.sand_supply_m = 15.0f;
    return cfg;
}

const terrain::TerrainData& erg_world() {
    static const terrain::TerrainData data = terrain::generate(erg_config());
    return data;
}

} // namespace

TEST(MundoDunes, LaRecetaApagaLoQueNoAplica) {
    const auto r = terrain::recipe_for(terrain::WorldKind::Dunes);
    EXPECT_FALSE(r.has_ocean);
    EXPECT_TRUE(r.aeolian_sand);
    EXPECT_FALSE(r.droplet_erosion);
    EXPECT_FALSE(r.rock_slope_processes);
    EXPECT_FALSE(r.surface_water);
    // Los demás mundos conservan sus procesos.
    const auto island = terrain::recipe_for(terrain::WorldKind::Island);
    EXPECT_FALSE(island.aeolian_sand);
    EXPECT_TRUE(island.droplet_erosion && island.rock_slope_processes && island.surface_water);
}

TEST(MotorEolico, ConservaLaMasaDeArenaExactamente) {
    const ae::WernerParams p = engine_params(300);
    std::vector<float> bed(static_cast<std::size_t>(kRes) * kRes);
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            bed[static_cast<std::size_t>(z) * kRes + x] =
                8.0f * std::sin(0.05f * static_cast<float>(x)) * std::cos(0.07f * static_cast<float>(z));
        }
    }
    auto sand = sheet(kRes, 6.0f, p.unit_m);
    const std::int64_t before = total(sand);
    const auto moved = ae::run_werner(sand, bed, p);
    EXPECT_GT(moved, 0u);
    EXPECT_EQ(total(sand), before);
    EXPECT_TRUE(std::all_of(sand.begin(), sand.end(), [](std::int32_t v) { return v >= 0; }));
}

TEST(MotorEolico, DeterministaPorSemilla) {
    ae::WernerParams p = engine_params(200);
    auto a = sheet(kRes, 8.0f, p.unit_m);
    auto b = a;
    auto c = a;
    ae::run_werner(a, {}, p);
    ae::run_werner(b, {}, p);
    p.seed = 100u;
    ae::run_werner(c, {}, p);
    EXPECT_EQ(a, b);
    EXPECT_NE(a, c);
}

TEST(MotorEolico, DeUnMantoLlanoSalenDunasAsimetricas) {
    const ae::WernerParams p = engine_params(2500);
    auto sand = sheet(kRes, 10.0f, p.unit_m);
    ae::run_werner(sand, {}, p);
    const std::vector<float> bed(sand.size(), 0.0f);
    const ae::ErgMetrics m = ae::measure_erg(to_metres(sand, p.unit_m), bed, kRes, kCell, 1.0f, 0.0f);
    std::printf("  motor: arena %.0f %%, max %.1f, avalancha %.1f %%, sotavento %.1f, "
                "barlovento %.1f, H %.0f/%.0f m, espaciado %.0f m\n",
                100.0 * m.sand_area_frac, static_cast<double>(m.max_sand_slope_deg),
                100.0 * m.slip_face_frac, static_cast<double>(m.lee_mean_slope_deg),
                static_cast<double>(m.stoss_mean_slope_deg),
                static_cast<double>(m.dune_height_p50_m),
                static_cast<double>(m.dune_height_p95_m), static_cast<double>(m.wavelength_m));
    // El manto se organiza: la arena se concentra en dunas y aflora la roca.
    EXPECT_LT(m.sand_area_frac, 0.8f);
    EXPECT_GT(m.dune_height_p95_m, 20.0f);
    // Caras de avalancha al reposo y nada por encima.
    EXPECT_GT(m.slip_face_frac, 0.05f);
    EXPECT_LE(m.max_sand_slope_deg, 35.0f);
}

TEST(MotorEolico, LaRelajacionDejaLaArenaAlReposoSinPerderMasa) {
    constexpr int res = 64;
    std::vector<float> bed(static_cast<std::size_t>(res) * res, 0.0f);
    std::vector<float> sand(bed.size(), 0.0f);
    // Torre de arena de 40 m en una celda de 2 m: muy por encima del reposo.
    sand[static_cast<std::size_t>(32) * res + 32] = 40.0f;
    const float tan_repose = std::tan(33.0f * 3.14159265f / 180.0f);
    const int iters = ae::relax_repose(sand, bed, res, 2.0f, tan_repose, 2000);
    EXPECT_LT(iters, 2000);
    EXPECT_NEAR(std::accumulate(sand.begin(), sand.end(), 0.0), 40.0, 1e-3);
    for (int z = 1; z < res - 1; ++z) {
        for (int x = 1; x < res - 1; ++x) {
            const std::size_t i = static_cast<std::size_t>(z) * res + x;
            ASSERT_LE(sand[i] - sand[i + 1], tan_repose * 2.0f + 0.01f);
            ASSERT_LE(sand[i] - sand[i + static_cast<std::size_t>(res)], tan_repose * 2.0f + 0.01f);
        }
    }
}

TEST(MotorEolico, ElBordeDeCrestaSeReconstruyeEntreLosFlancos) {
    // Duna 2D a lo largo de x (barlovento a 10°, sotavento a 33°) con el
    // remate redondeado como lo deja la interpolación de un grid de 10 m
    // (media móvil de 20 m). El borde vuelve a la intersección de los
    // flancos; los flancos planos no cambian.
    constexpr int res = 96;
    constexpr int half_window = 4; // 4 celdas de 2.5 m a cada lado
    const float cell = 2.5f;
    const float stoss = std::tan(10.0f * 3.14159265f / 180.0f);
    const float lee = std::tan(33.0f * 3.14159265f / 180.0f);
    const auto profile = [&](int x) {
        const float d = static_cast<float>(x - 48) * cell;
        return std::max(1.0f, d < 0.0f ? 30.0f + stoss * d : 30.0f - lee * d);
    };
    std::vector<float> bed(static_cast<std::size_t>(res) * res, 0.0f);
    std::vector<float> sand(bed.size());
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            float acc = 0.0f;
            for (int k = -half_window; k <= half_window; ++k) {
                acc += profile(std::clamp(x + k, 0, res - 1));
            }
            sand[static_cast<std::size_t>(z) * res + x] = acc / (2 * half_window + 1);
        }
    }
    const std::size_t row = static_cast<std::size_t>(40) * res;
    const float before_gap = profile(48) - sand[row + 48];
    const float stoss_before = sand[row + 30];
    const float lee_before = sand[row + 60];
    const double added = ae::sharpen_brinks(sand, bed, res, cell, 1.0f, 0.0f, 10.0f, 4.0f);
    EXPECT_GT(added, 0.0);
    EXPECT_GT(before_gap, 1.0f);
    EXPECT_LT(std::abs(profile(48) - sand[row + 48]), 0.25f * before_gap);
    EXPECT_FLOAT_EQ(sand[row + 30], stoss_before); // barlovento plano intacto
    EXPECT_FLOAT_EQ(sand[row + 60], lee_before);   // cara de avalancha intacta
}

TEST(MundoDunes, DeterministaPorSeed) {
    const auto b = terrain::generate(erg_config());
    EXPECT_EQ(terrain::heightfield_hash(erg_world().height), terrain::heightfield_hash(b.height));
    EXPECT_EQ(erg_world().material, b.material);
}

TEST(MundoDunes, SinAguaNiNieveNiMar) {
    const auto& data = erg_world();
    EXPECT_TRUE(std::all_of(data.hydrology.water_level.begin(), data.hydrology.water_level.end(),
                            [](float wl) { return std::isnan(wl); }));
    const auto count = [&](terrain::Material m) {
        return std::count(data.material.begin(), data.material.end(), m);
    };
    for (const auto m : {terrain::Material::Seabed, terrain::Material::Marsh,
                         terrain::Material::Snow, terrain::Material::RiverBed,
                         terrain::Material::LakeBed, terrain::Material::Forest,
                         terrain::Material::Grass}) {
        EXPECT_EQ(count(m), 0) << "material " << static_cast<int>(m);
    }
    const auto n = static_cast<double>(data.material.size());
    const double sand = static_cast<double>(count(terrain::Material::Sand)) / n;
    const double bare = static_cast<double>(count(terrain::Material::Gravel)
                                            + count(terrain::Material::Rock)) / n;
    std::printf("  erg: arena %.0f %%, grava+roca %.0f %%\n", 100.0 * sand, 100.0 * bare);
    EXPECT_GT(sand, 0.2);
    EXPECT_GT(bare, 0.05); // el sustrato aflora en las interdunas
}

TEST(MundoDunes, CarasDeAvalanchaYBarloventoTendido) {
    const auto m = terrain::measure_erg_world(erg_world());
    std::printf("%s", terrain::erg_report(erg_world()).c_str());
    EXPECT_LE(m.max_sand_slope_deg, 35.0f);
    EXPECT_GE(m.slip_face_frac, 0.05f);
    EXPECT_LE(m.slip_face_frac, 0.25f);
    EXPECT_GT(m.lee_mean_slope_deg, m.stoss_mean_slope_deg + 3.0f);
    // Altura de duna (cresta sobre la interduna) en el rango de un erg.
    EXPECT_GE(m.dune_height_p50_m, 20.0f);
    EXPECT_LE(m.dune_height_p50_m, 150.0f);
}

