// Contrato del mundo «volcan»: edificio volcánico construido por erupciones
// simuladas (coladas, piroclastos, cráter) y disecado entre ellas.

#include "terrain/ecology.h"
#include "terrain/generator.h"
#include "terrain/lithosol.h"
#include "terrain/preset.h"
#include "terrain/volcanism.h"
#include "terrain/volcano_history.h"
#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <queue>
#include <string>
#include <vector>

namespace {

namespace vol = terrain::volcanic;

// Plano inclinado que baja hacia +x con pendiente `slope`.
vol::Edifice inclined_plane(int res, float cell, float slope) {
    vol::Edifice ed(res, cell, -1.0e6f);
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            ed.ground[ed.idx(x, z)] = 400.0f - slope * cell * static_cast<float>(x);
        }
    }
    return ed;
}

// Mundo volcán del preset a resolución de test: el grid macro (~126 m)
// coincide con el grid de la historia antigua del preset a 4096².
terrain::TerrainConfig volcano_config() {
    terrain::TerrainConfig cfg;
    cfg.world = terrain::WorldKind::Volcano;
    cfg.seed = 20261206;
    cfg.resolution = 320;
    cfg.erosion_droplets = 8000;
    cfg.base_altitude_m = 500.0f;
    cfg.mountain_height_m = 2300.0f;
    cfg.snow_line_m = 3250.0f;
    cfg.treeline_m = 2150.0f;
    cfg.mean_precip_mm = 1800.0f;
    cfg.annual_range_c = 20.0f;
    cfg.river_flow_threshold = 8000.0f;
    return cfg;
}

const terrain::TerrainData& volcano_world() {
    static const terrain::TerrainData data = terrain::generate(volcano_config());
    return data;
}

// Historia sola, pequeña (cumbre objetivo baja: pocas erupciones).
terrain::VolcanoBuild small_history(std::uint32_t seed) {
    terrain::TerrainConfig cfg = volcano_config();
    cfg.seed = seed;
    cfg.mountain_height_m = 1200.0f;
    const terrain::Noise noise(cfg.seed);
    const int macro = 64;
    const terrain::PriorsContext ctx{noise, cfg, macro,
                                     cfg.size_m / static_cast<float>(macro - 1),
                                     {1.0f, 0.0f}, 0.25f, {0.6f, 0.8f}};
    return terrain::build_volcano(ctx);
}

// Perfil radial medio alrededor del centro del cono (máximo del relieve
// suavizado a ~1 km): cota media por anillos de kBinM.
struct RadialProfile {
    static constexpr float kBinM = 150.0f;
    std::vector<float> mean_h;
    int rim = 0;     // anillo del borde del cráter (cota media máxima)
    int base = 0;    // anillo más bajo fuera del borde
};

RadialProfile radial_profile(const terrain::Heightfield& hf) {
    const int res = hf.resolution();
    const float cell = hf.cell_size();
    const int k = std::max(1, static_cast<int>(1000.0f / cell));
    // Paso de ~40 m: el centro del cono no necesita más precisión.
    const int step = std::max(1, static_cast<int>(40.0f / cell));
    float best = -1e9f;
    int cx = res / 2;
    int cz = res / 2;
    for (int z = k; z < res - k; z += step) {
        for (int x = k; x < res - k; x += step) {
            float sum = 0.0f;
            for (int dz = -k; dz <= k; dz += step) {
                for (int dx = -k; dx <= k; dx += step) {
                    sum += hf.at(x + dx, z + dz);
                }
            }
            if (sum > best) {
                best = sum;
                cx = x;
                cz = z;
            }
        }
    }
    RadialProfile p;
    const int bins = static_cast<int>(8000.0f / RadialProfile::kBinM);
    std::vector<double> sum(static_cast<std::size_t>(bins), 0.0);
    std::vector<int> count(static_cast<std::size_t>(bins), 0);
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const float r = std::hypot(static_cast<float>(x - cx), static_cast<float>(z - cz))
                          * cell;
            const int b = static_cast<int>(r / RadialProfile::kBinM);
            if (b < bins) {
                sum[static_cast<std::size_t>(b)] += hf.at(x, z);
                ++count[static_cast<std::size_t>(b)];
            }
        }
    }
    for (int b = 0; b < bins && count[static_cast<std::size_t>(b)] > 0; ++b) {
        p.mean_h.push_back(static_cast<float>(sum[static_cast<std::size_t>(b)]
                                              / count[static_cast<std::size_t>(b)]));
    }
    p.rim = static_cast<int>(std::max_element(p.mean_h.begin(), p.mean_h.end())
                             - p.mean_h.begin());
    p.base = static_cast<int>(std::min_element(p.mean_h.begin() + p.rim, p.mean_h.end())
                              - p.mean_h.begin());
    return p;
}

// Pendiente media (grados) del tramo del perfil entre las cotas [lo, hi].
float band_slope_deg(const RadialProfile& p, float lo, float hi) {
    int first = -1;
    int last = -1;
    for (int b = p.rim; b <= p.base; ++b) {
        const float h = p.mean_h[static_cast<std::size_t>(b)];
        if (h >= lo && h <= hi) {
            first = first < 0 ? b : first;
            last = b;
        }
    }
    if (first < 0 || last <= first) {
        return 0.0f;
    }
    const float drop = p.mean_h[static_cast<std::size_t>(first)]
                     - p.mean_h[static_cast<std::size_t>(last)];
    return std::atan(drop / (static_cast<float>(last - first) * RadialProfile::kBinM))
         * 57.29578f;
}

// Profundidad de las depresiones cerradas (relleno priority-flood desde el
// borde menos el relieve).
std::vector<float> closed_depth(const terrain::Heightfield& hf) {
    const int res = hf.resolution();
    std::vector<float> fill(hf.data());
    std::vector<std::uint8_t> done(fill.size(), 0);
    using Cell = std::pair<float, int>;
    std::priority_queue<Cell, std::vector<Cell>, std::greater<>> open;
    for (int k = 0; k < res; ++k) {
        for (const int i : {k, (res - 1) * res + k, k * res, k * res + res - 1}) {
            if (!done[static_cast<std::size_t>(i)]) {
                done[static_cast<std::size_t>(i)] = 1;
                open.emplace(fill[static_cast<std::size_t>(i)], i);
            }
        }
    }
    while (!open.empty()) {
        const auto [h, i] = open.top();
        open.pop();
        const int x = i % res;
        const int z = i / res;
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int nx = x + dx;
                const int nz = z + dz;
                if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                    continue;
                }
                const auto j = static_cast<std::size_t>(nz * res + nx);
                if (done[j]) {
                    continue;
                }
                done[j] = 1;
                fill[j] = std::max(fill[j], h);
                open.emplace(fill[j], static_cast<int>(j));
            }
        }
    }
    for (std::size_t i = 0; i < fill.size(); ++i) {
        fill[i] -= hf.data()[i];
    }
    return fill;
}

} // namespace

TEST(MundoVolcano, EsUnRecorteSinOceano) {
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Volcano).has_ocean);
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Volcano).surface_lakes);
}

TEST(MundoVolcano, LaHistoriaEsDeterministaPorSeed) {
    const auto a = small_history(11);
    const auto b = small_history(11);
    const auto c = small_history(12);
    EXPECT_EQ(a.edifice.ground, b.edifice.ground);
    EXPECT_EQ(a.edifice.born_yr, b.edifice.born_yr);
    EXPECT_NE(a.edifice.ground, c.edifice.ground);
}

TEST(MundoVolcano, LoDepositadoEsLoErupcionadoAntesDeLaErosion) {
    const auto b = small_history(11);
    std::printf("  %d erupciones: emitido %.4g m3, construido %.4g, exportado %.4g, "
                "hundido %.4g\n",
                b.eruptions, b.erupted_m3, b.built_m3, b.exported_m3, b.subsided_m3);
    ASSERT_GT(b.eruptions, 20);
    const double expected = b.erupted_m3 - b.exported_m3 - b.subsided_m3;
    EXPECT_NEAR(b.built_m3, expected, 1e-3 * b.erupted_m3);
}

TEST(MundoVolcano, ConoConcavoConCrater) {
    const auto& data = volcano_world();
    const RadialProfile p = radial_profile(data.height);
    ASSERT_GT(p.base, p.rim);
    const float top = p.mean_h[static_cast<std::size_t>(p.rim)];
    const float low = p.mean_h[static_cast<std::size_t>(p.base)];
    const float relief = top - low;
    const float upper = band_slope_deg(p, low + 2.0f * relief / 3.0f, top);
    const float lower = band_slope_deg(p, low, low + relief / 3.0f);
    const std::vector<float> depth = closed_depth(data.height);
    const float crater = *std::max_element(depth.begin(), depth.end());
    std::printf("  cono: borde %.0f m, base %.0f m, desnivel %.0f m; pendiente tercio "
                "superior %.1f, inferior %.1f; crater %.0f m\n",
                top, low, relief, upper, lower, crater);
    EXPECT_GE(relief, 1500.0f);
    EXPECT_GE(upper, 25.0f);
    EXPECT_LE(upper, 35.0f);
    EXPECT_LT(lower, 12.0f);
    EXPECT_GE(crater, 100.0f);
}

// Medición del preset a resolución completa (~1 min): se corre a mano con
// --gtest_also_run_disabled_tests para las cifras del informe.
TEST(MundoVolcano, DISABLED_MedidasDelPreset) {
    const auto preset = terrain::load_preset(std::string(PT_PRESET_DIR) + "/volcan.json");
    ASSERT_TRUE(preset.has_value());
    const auto data = terrain::generate(preset->config);
    const RadialProfile p = radial_profile(data.height);
    const float top = p.mean_h[static_cast<std::size_t>(p.rim)];
    const float low = p.mean_h[static_cast<std::size_t>(p.base)];
    const float relief = top - low;
    const std::vector<float> depth = closed_depth(data.height);
    std::printf("  preset: cumbre %.0f m, borde medio %.0f, base %.0f, desnivel %.0f; tercio "
                "superior %.1f, inferior %.1f; crater %.0f m\n",
                *std::max_element(data.height.data().begin(), data.height.data().end()), top,
                low, relief, band_slope_deg(p, low + 2.0f * relief / 3.0f, top),
                band_slope_deg(p, low, low + relief / 3.0f),
                *std::max_element(depth.begin(), depth.end()));
}

TEST(MundoVolcano, SoloElCraterDeLaCumbreEstaCaliente) {
    const auto& data = volcano_world();
    const int lres = data.litho_res;
    ASSERT_EQ(data.ground_heat_c.size(), static_cast<std::size_t>(lres) * lres);
    const auto hottest =
        std::max_element(data.ground_heat_c.begin(), data.ground_heat_c.end());
    const auto at = static_cast<int>(hottest - data.ground_heat_c.begin());
    EXPECT_GT(*hottest, 1.5f);
    EXPECT_LT(*hottest, 10.0f);
    const float cell = data.height.size() / static_cast<float>(lres - 1);
    float summit = 0.0f; // cota máxima, para situar el foco en la cumbre
    float vent = 0.0f;
    for (int z = 0; z < lres; ++z) {
        for (int x = 0; x < lres; ++x) {
            const int k = (data.height.resolution() - 1) / (lres - 1);
            const float h = data.height.at(x * k, z * k);
            const float r = cell * std::hypot(static_cast<float>(x - at % lres),
                                              static_cast<float>(z - at / lres));
            summit = std::max(summit, h);
            vent = r < 1.0f ? h : vent;
            if (r > 1500.0f) {
                ASSERT_EQ(data.ground_heat_c[static_cast<std::size_t>(z) * lres + x], 0.0f);
            }
        }
    }
    EXPECT_GT(vent, 0.8f * summit);
}

TEST(MundoVolcano, LaLavaMasJovenNoTieneBosqueYLaViejaPuede) {
    const auto& data = volcano_world();
    const int res = data.height.resolution();
    const int lres = data.litho_res;
    ASSERT_EQ(data.surface_age_yr.size(), static_cast<std::size_t>(lres) * lres);
    // Lava joven: celda macro de lava (< 300 años) rodeada de lava igual de
    // joven, para no contar el margen, donde los campos macro se mezclan con
    // la superficie vecina a la escala de 126 m del test.
    const auto young_lava = [&](int mx, int mz) {
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int nx = std::clamp(mx + dx, 0, lres - 1);
                const int nz = std::clamp(mz + dz, 0, lres - 1);
                const auto n = static_cast<std::size_t>(nz * lres + nx);
                if (data.surface_age_yr[n] >= 300.0f || data.lithology[n] >= 0.25f) {
                    return false;
                }
            }
        }
        return true;
    };
    const auto to_macro = [&](int v) {
        return static_cast<int>(std::lround(static_cast<float>(v * (lres - 1))
                                            / static_cast<float>(res - 1)));
    };
    int young = 0;
    int young_forest = 0;
    int old = 0;
    int old_forest = 0;
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const int mx = to_macro(x);
            const int mz = to_macro(z);
            const auto m = static_cast<std::size_t>(mz * lres + mx);
            const float age = data.surface_age_yr[m];
            const bool forest =
                data.material[static_cast<std::size_t>(z * res + x)] == terrain::Material::Forest;
            if (young_lava(mx, mz)) {
                ++young;
                young_forest += forest ? 1 : 0;
            } else if (age > 20000.0f) {
                ++old;
                old_forest += forest ? 1 : 0;
            }
        }
    }
    std::printf("  lava joven: %d celdas (%d bosque); superficie vieja: %d (%d bosque)\n",
                young, young_forest, old, old_forest);
    ASSERT_GT(young, 0);
    EXPECT_EQ(young_forest, 0);
    EXPECT_GT(old_forest, 0);
}

// La cubierta de la roca volcánica sigue a la edad: nula en la lava recién
// enfriada, pioneras dispersas en la joven y césped con matorral en la vieja.
TEST(Litosol, LaCubiertaSigueLaSucesion) {
    const auto cover = [](float age_yr, float tan_slope, float altitude) {
        terrain::LithosolSite s;
        s.age_yr = age_yr;
        s.tan_slope = tan_slope;
        s.altitude = altitude;
        s.biome = terrain::Biome::Boreal;
        return terrain::lithosol_cover(s);
    };
    EXPECT_FLOAT_EQ(cover(20.0f, 0.3f, -0.5f).herb, 0.0f);
    EXPECT_FLOAT_EQ(cover(20.0f, 0.3f, -0.5f).shrub, 0.0f);
    const auto young = cover(500.0f, 0.3f, -0.5f);
    EXPECT_GT(young.herb, 0.03f);
    EXPECT_LT(young.herb, 0.20f);
    EXPECT_GT(young.shrub, 0.0f);
    EXPECT_FLOAT_EQ(young.tree, 0.0f);
    const auto old = cover(8447.0f, 0.65f, 0.1f); // falda de la toma suelo2
    EXPECT_GT(old.herb, 0.7f);
    EXPECT_GT(old.shrub, 0.7f);
    EXPECT_FLOAT_EQ(old.tree, 0.0f); // sobre el límite del bosque
    EXPECT_GT(cover(8447.0f, 0.4f, -0.5f).tree, 0.2f);
    // Ni la pared retiene césped ni la línea de nieve, matorral.
    EXPECT_LT(cover(8447.0f, 1.6f, -0.5f).herb, 0.01f);
    EXPECT_LT(cover(8447.0f, 0.3f, 1.0f).shrub, 0.01f);
}

TEST(Litosol, LaFaldaViejaDelVolcanTieneCubiertaSobreRoca) {
    const auto& data = volcano_world();
    const terrain::LithosolMapper mapper(data);
    const int res = data.height.resolution();
    const float k = static_cast<float>(data.litho_res - 1) / static_cast<float>(res - 1);
    double old_herb = 0.0;
    double young_herb = 0.0;
    int old_n = 0;
    int young_n = 0;
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const auto i = static_cast<std::size_t>(z * res + x);
            const float herb = mapper.at(x, z).herb;
            if (data.material[i] != terrain::Material::Rock) {
                ASSERT_FLOAT_EQ(herb, 0.0f); // el resto lo siembra su material
                continue;
            }
            if (data.height.at(x, z) > data.treeline_m) {
                continue;
            }
            const auto mx = std::lround(static_cast<float>(x) * k);
            const auto mz = std::lround(static_cast<float>(z) * k);
            const float age =
                data.surface_age_yr[static_cast<std::size_t>(mz * data.litho_res + mx)];
            if (age > 7500.0f) {
                old_herb += herb;
                ++old_n;
            } else if (age < 1000.0f) {
                young_herb += herb;
                ++young_n;
            }
        }
    }
    ASSERT_GT(old_n, 0);
    ASSERT_GT(young_n, 0);
    old_herb /= old_n;
    young_herb /= young_n;
    std::printf("  litosol: herbacea vieja %.2f (%d celdas), joven %.3f (%d)\n", old_herb, old_n,
                young_herb, young_n);
    EXPECT_GT(old_herb, 0.4);
    EXPECT_GT(young_herb, 0.005);
    EXPECT_LT(young_herb, 0.2);
}

// La roca de los demás mundos no es porosa: su siembra no cambia.
TEST(Litosol, SoloElMundoVolcanCubreLaRoca) {
    terrain::TerrainData data = volcano_world();
    data.config.world = terrain::WorldKind::Island;
    const terrain::LithosolMapper mapper(data);
    for (int z = 0; z < data.height.resolution(); z += 3) {
        for (int x = 0; x < data.height.resolution(); x += 3) {
            const auto c = mapper.at(x, z);
            ASSERT_EQ(c.herb + c.shrub + c.tree, 0.0f);
        }
    }
}

TEST(MundoVolcano, SinMarNiMarisma) {
    const auto& data = volcano_world();
    const auto count = [&](terrain::Material m) {
        return std::count(data.material.begin(), data.material.end(), m);
    };
    EXPECT_EQ(count(terrain::Material::Seabed), 0);
    EXPECT_EQ(count(terrain::Material::Marsh), 0);
    for (const float h : data.height.data()) {
        ASSERT_TRUE(std::isfinite(h));
    }
}

TEST(MundoVolcano, ElPresetCargaElMundoVolcan) {
    const auto loaded = terrain::load_preset(std::string(PT_PRESET_DIR) + "/volcan.json");
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->config.world, terrain::WorldKind::Volcano);
    EXPECT_GE(loaded->config.mountain_height_m, 1500.0f);
}

TEST(MotorLava, LaColadaBajaPorElPlanoYSeDetieneConEspesorFinito) {
    const int res = 200;
    const float cell = 20.0f;
    vol::Edifice ed = inclined_plane(res, cell, 0.12f);
    const vol::Edifice before = ed;
    const double v0 = ed.volume_m3();
    vol::LavaEruption ev;
    ev.vent = {20.0f, 100.0f};
    ev.volume_m3 = 2.0e7;
    ev.rate_m3s = 30.0f;
    ev.time_yr = 10.0f;
    const vol::LavaFlowReport rep = vol::erupt_lava(ed, ev);

    double sum_x = 0.0;
    double sum_w = 0.0;
    float max_t = 0.0f;
    int covered = 0;
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t i = ed.idx(x, z);
            const float t = ed.ground[i] - before.ground[i];
            if (t > 0.5f) {
                sum_x += static_cast<double>(t) * x;
                sum_w += t;
                ++covered;
                max_t = std::max(max_t, t);
            }
        }
    }
    std::printf("  colada: %d pasos, alcance %.0f m, espesor max %.1f m, ancho medio %.0f m, "
                "exportado %.0f m3\n",
                rep.steps, rep.runout_m, max_t,
                static_cast<float>(covered) * cell * cell / std::max(rep.runout_m, 1.0f),
                rep.exported_m3);
    ASSERT_GT(sum_w, 0.0);
    // Avanza cuesta abajo: el centro de masa queda claramente aguas abajo.
    EXPECT_GT(sum_x / sum_w, ev.vent.x + 10.0);
    // Se detiene dentro del dominio con espesor finito: ni película ni torre.
    EXPECT_DOUBLE_EQ(rep.exported_m3, 0.0);
    EXPECT_GT(max_t, 3.0f);
    EXPECT_LT(max_t, 120.0f);
    EXPECT_GT(rep.runout_m, 500.0f);
    // Conservación de masa: lo emitido está en el suelo.
    EXPECT_NEAR(ed.volume_m3() - v0, rep.emitted_m3, 1e-4 * rep.emitted_m3);
    EXPECT_NEAR(rep.emitted_m3, ev.volume_m3, 1e-6 * ev.volume_m3);
}

TEST(MotorLava, ElPiroclastoSeRelajaASuAnguloDeReposoConservandoMasa) {
    const int res = 128;
    const float cell = 10.0f;
    vol::Edifice ed(res, cell, -1.0e6f);
    const double v0 = ed.volume_m3();
    vol::TephraEruption ev;
    ev.vent = {64.0f, 64.0f};
    ev.ballistic_frac = 0.85f;
    ev.ballistic_range_m = 25.0f;
    ev.plume_decay_m = 200.0f;
    ev.time_yr = 5.0f;
    // La explosión que abre la boca arranca roca que cae con el juvenil.
    const double lithics = vol::excavate_crater(ed, ev.vent, 40.0f, 15.0f, ev.time_yr);
    ev.volume_m3 = 2.0e6 + lithics;
    const vol::TephraDeposit dep = vol::deposit_tephra(ed, ev);
    constexpr float kRepose = 0.65f;
    vol::relax_slopes(ed, dep.window, ev.time_yr, kRepose, 0.84f);
    // Casi todo cae dentro del grid; lo que cae se conserva al relajar.
    EXPECT_GT(dep.deposited_m3, 0.95 * ev.volume_m3);
    EXPECT_NEAR(ed.volume_m3() - v0, dep.deposited_m3 - lithics, 1e-4 * dep.deposited_m3);

    float max_slope = 0.0f;
    float peak = 0.0f;
    for (int z = 1; z < res - 1; ++z) {
        for (int x = 1; x < res - 1; ++x) {
            const float h = ed.ground[ed.idx(x, z)];
            peak = std::max(peak, h);
            const float s = std::max(std::abs(h - ed.ground[ed.idx(x + 1, z)]),
                                     std::abs(h - ed.ground[ed.idx(x, z + 1)]))
                          / cell;
            max_slope = std::max(max_slope, s);
        }
    }
    std::printf("  cono de escoria: altura %.0f m, pendiente max %.2f\n", peak, max_slope);
    EXPECT_GT(peak, 40.0f);
    EXPECT_LT(max_slope, kRepose * 1.15f);
    // Anillo balístico: la boca queda en un cráter, más baja que el borde.
    EXPECT_LT(ed.ground[ed.idx(64, 64)], peak - 1.0f);
}
