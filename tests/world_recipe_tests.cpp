// Tipos de mundo: la receta decide el contorno y los procesos del pipeline.
// Estos tests fijan el contrato de los recortes de tierra firme (sin océano)
// frente a la isla, que conserva los suyos en terrain_tests.cpp.

#include "terrain/generator.h"
#include "terrain/lem.h"
#include "terrain/preset.h"
#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace {

terrain::TerrainConfig range_config() {
    terrain::TerrainConfig cfg;
    cfg.world = terrain::WorldKind::MountainRange;
    cfg.seed = 7;
    cfg.resolution = 256;
    cfg.size_m = 5000.0f;
    cfg.erosion_droplets = 8000;
    cfg.base_altitude_m = 900.0f;
    cfg.mountain_height_m = 2000.0f;
    cfg.snow_line_m = 2700.0f;
    cfg.treeline_m = 2100.0f;
    cfg.river_flow_threshold = 3840.0f;
    return cfg;
}

float effective_river_threshold(const terrain::TerrainConfig& cfg) {
    const float res = static_cast<float>(cfg.resolution);
    return cfg.river_flow_threshold * (res * res) / (1024.0f * 1024.0f);
}

// Recorre las celdas del borde del dominio.
template <typename Fn>
void for_each_border_cell(int res, const Fn& fn) {
    for (int k = 0; k < res; ++k) {
        fn(k, 0);
        fn(k, res - 1);
        fn(0, k);
        fn(res - 1, k);
    }
}

} // namespace

TEST(Receta, LaIslaTieneOceanoYLaCordilleraNo) {
    EXPECT_TRUE(terrain::recipe_for(terrain::WorldKind::Island).has_ocean);
    EXPECT_FLOAT_EQ(terrain::recipe_for(terrain::WorldKind::Island).sim_margin, 0.0f);
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::MountainRange).has_ocean);
    EXPECT_GT(terrain::recipe_for(terrain::WorldKind::MountainRange).sim_margin, 0.0f);
}

TEST(Receta, ElNombreDelMundoVaYVuelve) {
    for (const auto kind :
         {terrain::WorldKind::Island, terrain::WorldKind::MountainRange}) {
        const auto parsed = terrain::parse_world_kind(terrain::world_kind_name(kind));
        ASSERT_TRUE(parsed.has_value());
        EXPECT_EQ(*parsed, kind);
    }
    EXPECT_FALSE(terrain::parse_world_kind("no-existe").has_value());
}

TEST(Receta, ElPresetConservaElTipoDeMundoYElClima) {
    terrain::TerrainConfig cfg = range_config();
    cfg.mean_precip_mm = 1400.0f;
    cfg.annual_range_c = 18.0f;
    const auto path = std::filesystem::temp_directory_path() / "pt-preset-mundo.json";
    ASSERT_TRUE(terrain::save_preset(path.string(), cfg, 0));
    const auto loaded = terrain::load_preset(path.string());
    std::filesystem::remove(path);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->config.world, terrain::WorldKind::MountainRange);
    EXPECT_FLOAT_EQ(loaded->config.base_altitude_m, cfg.base_altitude_m);
    EXPECT_FLOAT_EQ(loaded->config.mean_precip_mm, cfg.mean_precip_mm);
    EXPECT_FLOAT_EQ(loaded->config.annual_range_c, cfg.annual_range_c);
}

TEST(Receta, UnPresetConMundoDesconocidoNoCarga) {
    const auto path = std::filesystem::temp_directory_path() / "pt-preset-raro.json";
    {
        std::FILE* f = std::fopen(path.string().c_str(), "w");
        ASSERT_NE(f, nullptr);
        std::fputs("{\"world\": \"planeta-anillo\", \"seed\": 3}\n", f);
        std::fclose(f);
    }
    const auto loaded = terrain::load_preset(path.string());
    std::filesystem::remove(path);
    EXPECT_FALSE(loaded.has_value());
}

TEST(Cordillera, DeterministaPorSeed) {
    const auto cfg = range_config();
    const auto a = terrain::generate(cfg);
    const auto b = terrain::generate(cfg);
    EXPECT_EQ(terrain::heightfield_hash(a.height), terrain::heightfield_hash(b.height));
    EXPECT_EQ(a.material, b.material);
}

TEST(Cordillera, NoHayMarNiCostaEnElRecorte) {
    const auto cfg = range_config();
    const auto data = terrain::generate(cfg);

    const float min_h = *std::min_element(data.height.data().begin(),
                                          data.height.data().end());
    // Todo el recorte queda por encima del nivel de base exterior (con el
    // margen de la incisión de los cauces que salen).
    EXPECT_GT(min_h, cfg.base_altitude_m - 50.0f);
    for (const float h : data.height.data()) {
        ASSERT_TRUE(std::isfinite(h));
    }
    const auto count = [&](terrain::Material m) {
        return std::count(data.material.begin(), data.material.end(), m);
    };
    EXPECT_EQ(count(terrain::Material::Seabed), 0);
    EXPECT_EQ(count(terrain::Material::Marsh), 0);
    ASSERT_EQ(data.wave_energy.size(), data.material.size());
    EXPECT_TRUE(std::all_of(data.wave_energy.begin(), data.wave_energy.end(),
                            [](float e) { return e == 0.0f; }));
}

TEST(Cordillera, ElRelieveCruzaElBordeDelRecorte) {
    // Un macizo aislado cae al nivel de base en sus cuatro lados; un recorte
    // corta crestas y valles: en el borde hay relieve alto y, entre el punto
    // más alto y el más bajo del borde, buena parte del desnivel del mundo.
    const auto cfg = range_config();
    const auto data = terrain::generate(cfg);
    const auto& hf = data.height;
    const int res = hf.resolution();
    const auto [min_it, max_it] =
        std::minmax_element(hf.data().begin(), hf.data().end());
    const float relief = *max_it - *min_it;

    float border_min = *max_it;
    float border_max = *min_it;
    for_each_border_cell(res, [&](int x, int z) {
        border_min = std::min(border_min, hf.at(x, z));
        border_max = std::max(border_max, hf.at(x, z));
    });
    std::printf("  cordillera: relieve %.0f m, borde %.0f..%.0f m (min mundo %.0f)\n",
                relief, border_min, border_max, *min_it);
    EXPECT_GT(relief, 400.0f);
    EXPECT_GT(border_max - *min_it, 0.5f * relief);
}

TEST(Cordillera, LosRiosSalenPorElBordeSinRemanso) {
    const auto cfg = range_config();
    const auto data = terrain::generate(cfg);
    const auto& hf = data.height;
    const int res = hf.resolution();
    const float threshold = effective_river_threshold(cfg);

    int river_exits = 0;
    for_each_border_cell(res, [&](int x, int z) {
        const std::size_t i =
            static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
            + static_cast<std::size_t>(x);
        if (data.hydrology.flow[i] >= threshold) {
            ++river_exits;
        }
    });
    EXPECT_GT(river_exits, 0);

    // Sin remanso marino: ninguna lámina de río se hunde hacia la cota del
    // mar (el fallo que daría tratar la salida del recorte como una boca).
    for (std::size_t i = 0; i < data.hydrology.water_level.size(); ++i) {
        const float wl = data.hydrology.water_level[i];
        if (std::isnan(wl)) {
            continue;
        }
        ASSERT_GT(wl, cfg.base_altitude_m - 50.0f);
        // Tolerancia: garganta máxima que talla el cauce bajo su lámina.
        ASSERT_LT(hf.data()[i] - wl, 30.0f);
    }
}

TEST(Lem, ConBordeCerradoTodoDrenaAlNivelDeBase) {
    // Nivel de base en la columna x = 0; el resto del borde es pared. Sin el
    // manejo de lagos dirigido a los desagües reales, los mínimos locales
    // pegados a la pared son sumideros que suben con el uplift sin erosionar
    // y su cuenca se infla hasta el budget completo. El relieve de equilibrio
    // de este dominio (5 km de recorrido a uplift pleno) ronda los 2.6 km y
    // no depende del budget: con un budget de 8 km, una cuenca inflada se
    // distingue sin ambigüedad.
    const int res = 128;
    const float cell = 40.0f;
    const float budget_m = 8000.0f;
    std::vector<float> uplift(static_cast<std::size_t>(res) * res, 1.0f);
    for (int z = 0; z < res; ++z) {
        uplift[static_cast<std::size_t>(z) * res] = 0.0f;
    }
    const auto h = terrain::run_lem(uplift, {}, res, cell, budget_m, 150, {0.0f, 0.0f},
                                    {}, nullptr, /*closed_border=*/true);

    const float max_h = *std::max_element(h.begin(), h.end());
    std::printf("  LEM borde cerrado: cumbre %.0f m (budget %.0f m)\n", max_h, budget_m);
    EXPECT_LT(max_h, 0.5f * budget_m);
    // El relieve sube al alejarse del nivel de base.
    const auto column_mean = [&](int x) {
        double sum = 0.0;
        for (int z = 0; z < res; ++z) {
            sum += static_cast<double>(h[static_cast<std::size_t>(z) * res + x]);
        }
        return sum / res;
    };
    EXPECT_LT(column_mean(4), column_mean(res / 2));
    for (int z = 0; z < res; ++z) {
        EXPECT_FLOAT_EQ(h[static_cast<std::size_t>(z) * res], 0.0f);
    }
}
