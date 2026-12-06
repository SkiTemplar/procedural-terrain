// Contrato del mundo «luna»: superficie lunar esculpida por impactos, sin agua
// ni aire. Los tests de mecánica usan grids pequeños con un solo cráter; los
// del pipeline, el mundo completo a 256².

#include "terrain/generator.h"
#include "terrain/impacts.h"
#include "terrain/world_recipe.h"
#include "terrain/worlds/moon.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <vector>

namespace {

namespace im = terrain::impacts;

// Pike (1977): profundidad/diámetro y altura del borde de un cráter simple.
constexpr float kPikeDepthRatio = 0.196f;
constexpr float kPikeRimRatio = 0.036f;
constexpr float kPikeTolerance = 0.20f;

// Grid de prueba centrado en el origen.
struct TestGrid {
    int res;
    float cell;
    std::vector<float> h;

    TestGrid(int r, float c) : res(r), cell(c), h(static_cast<size_t>(r) * r, 0.0f) {}

    float origin() const { return -0.5f * cell * static_cast<float>(res - 1); }
    float wx(int x) const { return origin() + cell * static_cast<float>(x); }
    im::Surface surface() { return {res, cell, origin(), h, {}, {}}; }
    float at(int x, int z) const { return h[static_cast<size_t>(z) * res + x]; }
};

// Profundidad borde-suelo de un cráter centrado en (cx, cz) sobre un plano a
// cota 0: cresta máxima en el anillo del borde menos el mínimo del cuenco.
struct CraterMeasure {
    float rim = 0.0f;
    float floor = 0.0f;
};

CraterMeasure measure(const TestGrid& g, float cx, float cz, float radius) {
    CraterMeasure m{-1e9f, 1e9f};
    for (int z = 0; z < g.res; ++z) {
        for (int x = 0; x < g.res; ++x) {
            const float r = std::hypot(g.wx(x) - cx, g.wx(z) - cz) / radius;
            if (r < 1.5f) {
                m.rim = std::max(m.rim, g.at(x, z));
                m.floor = std::min(m.floor, g.at(x, z));
            }
        }
    }
    return m;
}

terrain::TerrainConfig moon_config(std::uint32_t seed) {
    terrain::TerrainConfig cfg;
    cfg.world = terrain::WorldKind::Moon;
    cfg.seed = seed;
    cfg.resolution = 256;
    cfg.size_m = 10000.0f;
    cfg.base_altitude_m = 1500.0f;
    cfg.talus_slope = 0.70f;
    return cfg;
}

// Pendiente de log N(>D) frente a log D por mínimos cuadrados, contando solo
// los centros dentro del recorte.
double cumulative_slope(const std::vector<im::Impact>& list, float half, double d0,
                        double d1) {
    std::vector<double> xs;
    std::vector<double> ys;
    for (double d = d0; d <= d1 * 1.0001; d *= std::pow(2.0, 0.25)) {
        const auto n = std::count_if(list.begin(), list.end(), [&](const im::Impact& i) {
            return i.diameter_m >= d && std::abs(i.x_m) < half && std::abs(i.z_m) < half;
        });
        if (n > 0) {
            xs.push_back(std::log(d));
            ys.push_back(std::log(static_cast<double>(n)));
        }
    }
    const double mx = std::accumulate(xs.begin(), xs.end(), 0.0) / static_cast<double>(xs.size());
    const double my = std::accumulate(ys.begin(), ys.end(), 0.0) / static_cast<double>(ys.size());
    double sxy = 0.0;
    double sxx = 0.0;
    for (size_t k = 0; k < xs.size(); ++k) {
        sxy += (xs[k] - mx) * (ys[k] - my);
        sxx += (xs[k] - mx) * (xs[k] - mx);
    }
    return sxy / sxx;
}

} // namespace

TEST(MundoMoon, EsUnRecorteSinAguaAireNiVida) {
    const auto moon = terrain::recipe_for(terrain::WorldKind::Moon);
    EXPECT_FALSE(moon.has_ocean);
    EXPECT_EQ(moon.relief, terrain::ReliefEngine::Impacts);
    EXPECT_FALSE(moon.has_water);
    EXPECT_FALSE(moon.has_atmosphere);
    EXPECT_FALSE(moon.has_life);
    EXPECT_LT(moon.sun_altitude_deg, terrain::kSunAltitudeDeg);
    // Los campos nuevos no cambian ningún otro mundo.
    for (const auto kind : terrain::kAllWorldKinds) {
        if (kind == terrain::WorldKind::Moon) {
            continue;
        }
        const auto r = terrain::recipe_for(kind);
        EXPECT_EQ(r.relief, terrain::ReliefEngine::Lem);
        EXPECT_TRUE(r.has_water && r.has_atmosphere && r.has_life);
        EXPECT_FLOAT_EQ(r.sun_altitude_deg, terrain::kSunAltitudeDeg);
    }
}

TEST(MundoMoon, UnImpactoAisladoCumpleLaMorfometriaDePike) {
    TestGrid g(401, 5.0f);
    const float d = 600.0f;
    im::Surface s = g.surface();
    im::apply_impact(s, {0.0f, 0.0f, d, 1.0f}, false);
    const CraterMeasure m = measure(g, 0.0f, 0.0f, 0.5f * d);
    EXPECT_NEAR((m.rim - m.floor) / d, kPikeDepthRatio, kPikeTolerance * kPikeDepthRatio);
    EXPECT_NEAR(m.rim / d, kPikeRimRatio, kPikeTolerance * kPikeRimRatio);
}

TEST(MundoMoon, ElImpactoConservaVolumenDeFormaAproximada) {
    TestGrid g(401, 5.0f);
    im::Surface s = g.surface();
    im::apply_impact(s, {0.0f, 0.0f, 500.0f, 1.0f}, false);
    double excavated = 0.0;
    double deposited = 0.0;
    for (const float h : g.h) {
        (h < 0.0f ? excavated : deposited) += std::abs(h);
    }
    ASSERT_GT(excavated, 0.0);
    // Excavado ≈ borde + eyecta (el borde incluye levantamiento estructural).
    EXPECT_NEAR(deposited / excavated, 1.0, 0.2);
}

TEST(MundoMoon, LaExcavacionRespetaLaPendienteRegional) {
    TestGrid g(401, 5.0f);
    const float slope = 0.10f;
    for (int z = 0; z < g.res; ++z) {
        for (int x = 0; x < g.res; ++x) {
            g.h[static_cast<size_t>(z) * g.res + x] = slope * g.wx(x);
        }
    }
    const float d = 400.0f;
    const float cx = 50.0f;
    im::Surface s = g.surface();
    im::apply_impact(s, {cx, 0.0f, d, 1.0f}, false);
    // El fondo queda a la profundidad de Pike bajo el plano regional en el
    // centro, no bajo un plano horizontal ni bajo la cota de un borde.
    const int ci = static_cast<int>(std::lround((cx - g.origin()) / g.cell));
    const int cz = (g.res - 1) / 2;
    const float below = g.at(ci, cz) - slope * g.wx(ci);
    const float expected = -(kPikeDepthRatio - kPikeRimRatio) * d;
    EXPECT_NEAR(below, expected, kPikeTolerance * std::abs(expected));
    // Lejos del cráter, el terreno previo intacto.
    EXPECT_FLOAT_EQ(g.at(2, 2), slope * g.wx(2));
}

TEST(MundoMoon, LaDifusionDegradaElCraterViejo) {
    TestGrid g(301, 10.0f);
    const float d = 400.0f;
    im::Surface s = g.surface();
    im::apply_impact(s, {-700.0f, 0.0f, d, 3.0f}, false);
    const double volume_before = std::accumulate(g.h.begin(), g.h.end(), 0.0);
    im::diffuse(g.h, g.res, g.cell, 4000.0f); // κ·t: 1.5 m²/Myr durante ~2.7 Ga
    const double volume_after = std::accumulate(g.h.begin(), g.h.end(), 0.0);
    im::apply_impact(s, {700.0f, 0.0f, d, 0.1f}, false);
    const CraterMeasure old_c = measure(g, -700.0f, 0.0f, 0.5f * d);
    const CraterMeasure young = measure(g, 700.0f, 0.0f, 0.5f * d);
    EXPECT_LT(old_c.rim - old_c.floor, 0.8f * (young.rim - young.floor));
    EXPECT_LT(old_c.rim, young.rim);
    // Flujo nulo en el borde: la difusión no crea ni destruye material.
    EXPECT_NEAR(volume_after, volume_before, 1e-3 * std::abs(volume_before) + 1.0);
}

TEST(MundoMoon, LosTamanosSiguenLaLeyDePotencias) {
    im::HistoryParams p;
    p.seed = 11;
    // Cráteres bajo el codo: pendiente acumulada -3. El ajuste queda lejos
    // del diámetro máximo: el truncado empina la cola de N(>D).
    p.domain_m = 20000.0f;
    p.min_diameter_m = 50.0f;
    p.max_diameter_m = 4000.0f;
    const auto small = im::sample_history(p);
    EXPECT_NEAR(cumulative_slope(small, 10000.0f, 100.0, 500.0),
                -p.production.slope_small, 0.15);
    // Sobre el codo: pendiente -2 (dominio grande para tener muestra).
    p.domain_m = 400000.0f;
    p.min_diameter_m = 1000.0f;
    p.max_diameter_m = 128000.0f;
    const auto large = im::sample_history(p);
    EXPECT_NEAR(cumulative_slope(large, 200000.0f, 1000.0, 8000.0),
                -p.production.slope_large, 0.1);
    // Orden cronológico y edades dentro de la historia.
    for (size_t k = 1; k < small.size(); ++k) {
        ASSERT_GE(small[k - 1].age_ga, small[k].age_ga);
    }
    EXPECT_LE(small.front().age_ga, p.surface_age_ga);
    EXPECT_GE(small.back().age_ga, 0.0f);
}

TEST(MundoMoon, LaHistoriaEsDeterministaYEstableConLaResolucion) {
    const auto fine = terrain::moon_history_params(moon_config(5));
    auto coarse = fine;
    coarse.min_diameter_m = 3.0f * fine.min_diameter_m; // sigue bajo el codo
    ASSERT_LT(coarse.min_diameter_m, coarse.production.knee_m);
    const auto a = im::sample_history(fine);
    const auto b = im::sample_history(fine);
    ASSERT_EQ(a.size(), b.size());
    for (size_t k = 0; k < a.size(); ++k) {
        ASSERT_EQ(a[k].x_m, b[k].x_m);
        ASSERT_EQ(a[k].age_ga, b[k].age_ga);
    }
    // Los cráteres kilométricos no dependen del diámetro mínimo simulado.
    const auto big = [](const std::vector<im::Impact>& v) {
        std::vector<float> d;
        for (const auto& i : v) {
            if (i.diameter_m >= 1000.0f) {
                d.push_back(i.x_m + 7.0f * i.diameter_m);
            }
        }
        std::sort(d.begin(), d.end());
        return d;
    };
    EXPECT_EQ(big(a), big(im::sample_history(coarse)));
    EXPECT_FALSE(big(a).empty());
}

TEST(MundoMoon, GeneraRegolitoSinAguaNiVida) {
    const terrain::TerrainConfig cfg = moon_config(5);
    const terrain::TerrainData a = terrain::generate(cfg);
    const terrain::TerrainData b = terrain::generate(cfg);
    ASSERT_EQ(a.height.data(), b.height.data()); // determinista por seed
    ASSERT_EQ(a.material, b.material);

    const auto& h = a.height.data();
    EXPECT_TRUE(std::none_of(h.begin(), h.end(), [](float v) { return std::isnan(v); }));
    EXPECT_GT(*std::min_element(h.begin(), h.end()), cfg.sea_level);
    const auto [lo, hi] = std::minmax_element(h.begin(), h.end());
    EXPECT_GT(*hi - *lo, 100.0f); // relieve de cráteres, no un plano

    using terrain::Material;
    for (const Material m : a.material) {
        ASSERT_TRUE(m == Material::Sand || m == Material::Rock || m == Material::Gravel)
            << "material " << static_cast<int>(m);
    }
    EXPECT_TRUE(std::all_of(a.hydrology.water_level.begin(), a.hydrology.water_level.end(),
                            [](float w) { return std::isnan(w); }));
    EXPECT_TRUE(std::all_of(a.forest_density.begin(), a.forest_density.end(),
                            [](float f) { return f == 0.0f; }));
    ASSERT_EQ(a.surface_albedo.size(), h.size());
    const auto [amin, amax] =
        std::minmax_element(a.surface_albedo.begin(), a.surface_albedo.end());
    EXPECT_GE(*amin, 0.05f);
    EXPECT_LE(*amax, 0.40f);
}

TEST(MundoMoon, ElMarEsLisoYOscuro) {
    // Primer seed cuya historia incluye una inundación de lava.
    std::uint32_t seed = 1;
    while (!terrain::moon_mare_event(moon_config(seed)).happens) {
        ++seed;
    }
    const terrain::TerrainData d = terrain::generate(moon_config(seed));
    const int res = d.height.resolution();
    double mare_slope = 0.0;
    double land_slope = 0.0;
    size_t mare = 0;
    size_t land = 0;
    for (int z = 1; z < res - 1; ++z) {
        for (int x = 1; x < res - 1; ++x) {
            const size_t i = static_cast<size_t>(z) * res + x;
            const glm::vec3 n = d.height.normal_at(x, z);
            const double tan_s = std::sqrt(std::max(0.0f, 1.0f - n.y * n.y)) / n.y;
            if (d.surface_albedo[i] < 0.10f) {
                mare_slope += tan_s;
                ++mare;
            } else {
                land_slope += tan_s;
                ++land;
            }
        }
    }
    ASSERT_GT(mare, static_cast<size_t>(res) * res / 20) << "seed " << seed;
    ASSERT_GT(land, 0u);
    EXPECT_LT(mare_slope / static_cast<double>(mare),
              0.5 * land_slope / static_cast<double>(land));
}
