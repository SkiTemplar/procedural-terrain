// Contrato del mundo «canon»: meseta árida diseccionada por un río alóctono
// sobre una serie de estratos horizontales duros y blandos.

#include "terrain/generator.h"
#include "terrain/lem.h"
#include "terrain/preset.h"
#include "terrain/river_ribbon.h"
#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#ifndef PT_PRESET_DIR
#error "canyon_tests necesita PT_PRESET_DIR (CMakeLists.txt)"
#endif

namespace {

// El cañón necesita resolver cantiles de ~100 m sobre 10 km: a 256² el grid
// macro del LEM tiene celdas de 160 m y el perfil escalonado no existe. A
// 1024² (celda macro de 39 m) ya emerge.
constexpr int kTestResolution = 1024;

terrain::TerrainConfig canyon_config(int resolution) {
    const auto preset = terrain::load_preset(std::string(PT_PRESET_DIR) + "/canon.json");
    terrain::TerrainConfig cfg = preset ? preset->config : terrain::TerrainConfig{};
    cfg.resolution = resolution;
    const float area_k = static_cast<float>(resolution) / 4096.0f;
    cfg.erosion_droplets = static_cast<int>(400000.0f * area_k * area_k);
    return cfg;
}

float slope_deg(const terrain::Heightfield& hf, int x, int z) {
    const glm::vec3 n = hf.normal_at(x, z);
    return std::acos(std::clamp(n.y, -1.0f, 1.0f)) * 57.29578f;
}

float river_threshold(const terrain::TerrainConfig& cfg) {
    const float res = static_cast<float>(cfg.resolution);
    return cfg.river_flow_threshold * res * res / (1024.0f * 1024.0f);
}

float percentile(std::vector<float> v, float q) {
    const auto k = static_cast<std::ptrdiff_t>(q * static_cast<float>(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + k, v.end());
    return v[static_cast<std::size_t>(k)];
}

// Lado del borde más cercano a (x, z) en un grid res²: 0 = z mín, 1 = z máx,
// 2 = x mín, 3 = x máx.
int nearest_side(int x, int z, int res) {
    const std::array<int, 4> d{z, res - 1 - z, x, res - 1 - x};
    return static_cast<int>(std::min_element(d.begin(), d.end()) - d.begin());
}

struct RiverPorts {
    int entry_side = -1;
    int exit_side = -1;
    float entry_cells = 0.0f; // caudal exterior que entra, en celdas finas
    float exit_flow = 0.0f;   // caudal en la celda de salida
};

// Entrada: la celda macro con más aporte exterior. Salida: la celda de borde
// con más caudal (el río principal sale por ella).
RiverPorts river_ports(const terrain::TerrainData& data) {
    RiverPorts ports;
    const int lr = data.litho_res;
    const auto& inflow = data.inflow_m2;
    if (inflow.empty()) {
        return ports;
    }
    const auto in_it = std::max_element(inflow.begin(), inflow.end());
    const auto in_i = static_cast<int>(in_it - inflow.begin());
    ports.entry_side = nearest_side(in_i % lr, in_i / lr, lr);
    const float cell = data.height.cell_size();
    ports.entry_cells = *in_it / (cell * cell);

    const int res = data.height.resolution();
    const auto& flow = data.hydrology.flow;
    for (int k = 0; k < res; ++k) {
        for (const auto [x, z] : {std::pair{k, 0}, std::pair{k, res - 1}, std::pair{0, k},
                                  std::pair{res - 1, k}}) {
            const float f = flow[static_cast<std::size_t>(z) * res + x];
            if (f > ports.exit_flow) {
                ports.exit_flow = f;
                ports.exit_side = nearest_side(x, z, res);
            }
        }
    }
    return ports;
}

// Modas del histograma de cotas de tierra seca (bins de 10 m suavizados): un
// pico cuenta si domina ±kModeHalfWindow bins y reúne al menos el 0.5 % de
// la superficie en su bin.
int height_modes(const terrain::TerrainData& data) {
    constexpr float kBinM = 10.0f;
    constexpr int kModeHalfWindow = 6;
    const auto& h = data.height.data();
    const auto [lo, hi] = std::minmax_element(h.begin(), h.end());
    const int bins = static_cast<int>((*hi - *lo) / kBinM) + 1;
    std::vector<double> hist(static_cast<std::size_t>(bins), 0.0);
    std::size_t dry = 0;
    for (std::size_t i = 0; i < h.size(); ++i) {
        if (!std::isnan(data.hydrology.water_level[i])) {
            continue;
        }
        hist[static_cast<std::size_t>((h[i] - *lo) / kBinM)] += 1.0;
        ++dry;
    }
    std::vector<double> smooth(hist.size(), 0.0);
    for (int b = 0; b < bins; ++b) {
        for (int d = -1; d <= 1; ++d) {
            smooth[static_cast<std::size_t>(b)] +=
                hist[static_cast<std::size_t>(std::clamp(b + d, 0, bins - 1))] / 3.0;
        }
    }
    int modes = 0;
    for (int b = 0; b < bins; ++b) {
        const double v = smooth[static_cast<std::size_t>(b)];
        bool peak = v >= 0.005 * static_cast<double>(dry);
        for (int d = -kModeHalfWindow; d <= kModeHalfWindow && peak; ++d) {
            const int o = b + d;
            if (d != 0 && o >= 0 && o < bins && smooth[static_cast<std::size_t>(o)] > v) {
                peak = false;
            }
        }
        modes += peak ? 1 : 0;
    }
    return modes;
}

} // namespace

TEST(MundoCanyon, EsUnRecorteSinOceanoConEstratosYAporteExterior) {
    const auto recipe = terrain::recipe_for(terrain::WorldKind::Canyon);
    EXPECT_FALSE(recipe.has_ocean);
    EXPECT_FALSE(recipe.crag_terraces);
    EXPECT_TRUE(recipe.exterior_inflow);
    EXPECT_EQ(terrain::parse_world_kind("canon"), terrain::WorldKind::Canyon);
}

namespace {

// LEM pequeño con nivel de base en la columna x = 0 y una serie de capas de
// 40 m que alterna roca blanda y dura (o neutra en todas, para el control).
struct StrataRun {
    std::vector<float> h;
    std::vector<float> top_final; // techo de la serie al final (marco del LEM)
    terrain::Stratigraphy strata;
};

constexpr int kLemRes = 96;
constexpr float kLemCell = 20.0f;
constexpr float kLemUpliftM = 400.0f;

StrataRun run_layered_lem(bool contrast) {
    const std::size_t n = static_cast<std::size_t>(kLemRes) * kLemRes;
    std::vector<float> uplift(n, 1.0f);
    for (int z = 0; z < kLemRes; ++z) {
        uplift[static_cast<std::size_t>(z) * kLemRes] = 0.0f;
    }
    terrain::LemOptions opt;
    for (int k = 0; k < 12; ++k) {
        const float lith = contrast ? (k % 2 == 0 ? 1.0f : 0.0f) : 0.5f;
        opt.strata.layers.push_back({40.0f, lith, 1.0f, {0.5f, 0.5f, 0.5f}});
    }
    opt.strata.res = kLemRes;
    opt.strata.top_m.assign(n, 10.0f);
    const auto h = terrain::run_lem(uplift, {}, kLemRes, kLemCell, kLemUpliftM, 150,
                                    {0.0f, 0.0f}, {}, nullptr, /*closed_border=*/true, opt);
    StrataRun run{h, std::vector<float>(n), opt.strata};
    for (std::size_t i = 0; i < n; ++i) {
        run.top_final[i] = opt.strata.top_m[i] + kLemUpliftM * uplift[i];
    }
    return run;
}

// Pendiente media (tan, a la vecina más baja) de las celdas cuya capa
// aflorante es dura (`hard`) o blanda, según la serie CON contraste.
float mean_slope_in(const StrataRun& run, const terrain::Stratigraphy& reference, bool hard) {
    double sum = 0.0;
    std::size_t count = 0;
    for (int z = 1; z < kLemRes - 1; ++z) {
        for (int x = 2; x < kLemRes - 1; ++x) {
            const std::size_t i = static_cast<std::size_t>(z) * kLemRes + x;
            const auto layer = reference.layer_at_depth(run.top_final[i] - run.h[i]);
            if ((layer % 2 == 1) != hard) {
                continue;
            }
            float drop = 0.0f;
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const std::size_t j = static_cast<std::size_t>(z + dz) * kLemRes + (x + dx);
                    const float d = (dx != 0 && dz != 0) ? 1.4142f : 1.0f;
                    drop = std::max(drop, (run.h[i] - run.h[j]) / (d * kLemCell));
                }
            }
            sum += drop;
            ++count;
        }
    }
    return count > 0 ? static_cast<float>(sum / static_cast<double>(count)) : 0.0f;
}

} // namespace

TEST(LemEstratos, LaCapaDuraSostieneCantilesYLaBlandaTaludes) {
    const StrataRun layered = run_layered_lem(true);
    const StrataRun uniform = run_layered_lem(false);
    const float hard = mean_slope_in(layered, layered.strata, true);
    const float soft = mean_slope_in(layered, layered.strata, false);
    // Control: las mismas franjas de cota sin contraste de roca. Ya difieren
    // algo (la cota se correlaciona con la posición en la ladera); el
    // contraste de roca tiene que separarlas mucho más.
    const float hard_ctrl = mean_slope_in(uniform, layered.strata, true);
    const float soft_ctrl = mean_slope_in(uniform, layered.strata, false);
    std::printf("  LEM estratos: tan media dura %.3f blanda %.3f (control %.3f / %.3f)\n", hard,
                soft, hard_ctrl, soft_ctrl);
    EXPECT_GT(hard, 2.0f * soft);
    EXPECT_GT(hard / soft, 1.5f * hard_ctrl / soft_ctrl);
}

TEST(LemEstratos, ElAporteExteriorLlegaAlNivelDeBase) {
    const int res = 64;
    const std::size_t n = static_cast<std::size_t>(res) * res;
    std::vector<float> uplift(n, 1.0f);
    for (int z = 0; z < res; ++z) {
        uplift[static_cast<std::size_t>(z) * res] = 0.0f;
    }
    terrain::LemOptions opt;
    opt.export_drainage = true;
    opt.inflow_m2.assign(n, 0.0f);
    const std::size_t entry = static_cast<std::size_t>(res / 2) * res + (res - 2);
    constexpr float kBasinM2 = 1.0e9f;
    opt.inflow_m2[entry] = kBasinM2;
    terrain::LemStats stats;
    terrain::run_lem(uplift, {}, res, 30.0f, 300.0f, 150, {0.0f, 0.0f}, {}, &stats, true, opt);
    ASSERT_EQ(stats.receiver.size(), n);
    // El camino D8 desde la entrada termina en el nivel de base con el caudal
    // exterior entero: ningún pit lo retiene por el camino.
    std::size_t c = entry;
    for (std::size_t steps = 0; steps < n && stats.receiver[c] != c; ++steps) {
        c = stats.receiver[c];
    }
    EXPECT_EQ(c % static_cast<std::size_t>(res), 0u);
    EXPECT_GE(stats.drainage_m2[c], kBasinM2);
}

TEST(MundoCanyon, DeterministaPorSeed) {
    terrain::TerrainConfig cfg = canyon_config(256);
    const auto a = terrain::generate(cfg);
    const auto b = terrain::generate(cfg);
    EXPECT_EQ(terrain::heightfield_hash(a.height), terrain::heightfield_hash(b.height));
    EXPECT_EQ(a.material, b.material);
    ASSERT_FALSE(a.strata.empty());
    EXPECT_EQ(a.strata.top_m, b.strata.top_m);
}

namespace {

void check_plateau_and_walls(const terrain::TerrainData& data) {
    const auto& hf = data.height;
    const int res = hf.resolution();
    std::size_t flat = 0;
    std::size_t wall = 0;
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const float s = slope_deg(hf, x, z);
            flat += s < 10.0f ? 1 : 0;
            wall += s > 50.0f ? 1 : 0;
        }
    }
    const double cells = static_cast<double>(res) * res;
    const double flat_frac = static_cast<double>(flat) / cells;
    const double wall_frac = static_cast<double>(wall) / cells;
    std::printf("  canon: meseta y bancos (<10 grados) %.1f %%, pared (>50 grados) %.1f %%\n",
                100.0 * flat_frac, 100.0 * wall_frac);
    EXPECT_GT(flat_frac, 0.35);
    EXPECT_GT(wall_frac, 0.05);
    EXPECT_LT(wall_frac, 0.20);
}

void check_canyon_depth(const terrain::TerrainData& data) {
    const auto& h = data.height.data();
    const auto& flow = data.hydrology.flow;
    const float main = 0.5f * *std::max_element(flow.begin(), flow.end());
    std::vector<float> bed;
    for (std::size_t i = 0; i < h.size(); ++i) {
        if (flow[i] >= main) {
            bed.push_back(h[i]);
        }
    }
    ASSERT_FALSE(bed.empty());
    const std::vector<float> all(h.begin(), h.end());
    const float plateau = percentile(all, 0.90f);
    const float floor = percentile(bed, 0.5f);
    std::printf("  canon: meseta (p90) %.0f m, fondo del río principal %.0f m, desnivel %.0f m\n",
                plateau, floor, plateau - floor);
    EXPECT_GE(plateau - floor, 400.0f);
}

void check_exogenous_river(const terrain::TerrainData& data) {
    const RiverPorts ports = river_ports(data);
    std::printf("  canon: entra por el lado %d con %.3g celdas de caudal exterior y sale por el %d "
                "con %.3g (umbral de río %.3g)\n",
                ports.entry_side, ports.entry_cells, ports.exit_side, ports.exit_flow,
                river_threshold(data.config));
    ASSERT_GE(ports.entry_side, 0);
    EXPECT_NE(ports.entry_side, ports.exit_side);
    EXPECT_GT(ports.entry_cells, river_threshold(data.config));
    // El caudal exterior cruza el recorte entero: sale con él.
    EXPECT_GE(ports.exit_flow, ports.entry_cells);
}

void check_stepped_relief(const terrain::TerrainData& data) {
    const int modes = height_modes(data);
    std::printf("  canon: %d modas en el histograma de cotas\n", modes);
    EXPECT_GE(modes, 2);
}

void check_arid_materials(const terrain::TerrainData& data) {
    const auto count = [&](terrain::Material m) {
        return std::count(data.material.begin(), data.material.end(), m);
    };
    EXPECT_EQ(count(terrain::Material::Seabed), 0);
    EXPECT_EQ(count(terrain::Material::Marsh), 0);
    EXPECT_EQ(count(terrain::Material::Snow), 0);
    const double cells = static_cast<double>(data.material.size());
    std::printf("  canon: roca %.1f %%, bosque %.1f %%, hierba %.1f %%, canchal %.1f %%\n",
                100.0 * static_cast<double>(count(terrain::Material::Rock)) / cells,
                100.0 * static_cast<double>(count(terrain::Material::Forest)) / cells,
                100.0 * static_cast<double>(count(terrain::Material::Grass)) / cells,
                100.0 * static_cast<double>(count(terrain::Material::Gravel)) / cells);
}

// Mayor desnivel de la lámina de río a menos de `radius` celdas de la celda.
float section_step(const terrain::TerrainData& data, std::size_t i, int radius) {
    const int res = data.height.resolution();
    const auto& hydro = data.hydrology;
    const int x = static_cast<int>(i % static_cast<std::size_t>(res));
    const int z = static_cast<int>(i / static_cast<std::size_t>(res));
    float step = 0.0f;
    for (int nz = std::max(z - radius, 0); nz <= std::min(z + radius, res - 1); ++nz) {
        for (int nx = std::max(x - radius, 0); nx <= std::min(x + radius, res - 1); ++nx) {
            const std::size_t j = static_cast<std::size_t>(nz) * res + nx;
            if (!std::isnan(hydro.water_level[j])) {
                step = std::max(step, std::abs(hydro.water_level[j] - hydro.water_level[i]));
            }
        }
    }
    return step;
}

// Vecina con más caudal que la celda: sin ella el eje del río se corta.
bool has_receiver(const terrain::TerrainData& data, std::size_t i) {
    const int res = data.height.resolution();
    const auto& flow = data.hydrology.flow;
    const int x = static_cast<int>(i % static_cast<std::size_t>(res));
    const int z = static_cast<int>(i / static_cast<std::size_t>(res));
    if (x == 0 || z == 0 || x == res - 1 || z == res - 1) {
        return true; // sale del recorte
    }
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (flow[static_cast<std::size_t>(z + dz) * res + (x + dx)] > flow[i]) {
                return true;
            }
        }
    }
    return false;
}

// Celda seca con agua a los dos lados en la misma sección: islote o tira.
bool is_dry_pocket(const terrain::TerrainData& data, int x, int z, int reach) {
    const int res = data.height.resolution();
    const auto wet = [&](int nx, int nz) {
        return nx >= 0 && nz >= 0 && nx < res && nz < res
            && !std::isnan(data.hydrology.water_level[static_cast<std::size_t>(nz) * res + nx]);
    };
    const auto wet_towards = [&](int dx, int dz) {
        for (int k = 1; k <= reach; ++k) {
            if (wet(x + dx * k, z + dz * k)) {
                return true;
            }
        }
        return false;
    };
    return !wet(x, z)
        && ((wet_towards(1, 0) && wet_towards(-1, 0)) || (wet_towards(0, 1) && wet_towards(0, -1)));
}

// Celdas secas encerradas en la sección del troncal, a `reach` celdas del eje.
int count_dry_pockets(const terrain::TerrainData& data, float trunk, int reach) {
    const int res = data.height.resolution();
    const auto& flow = data.hydrology.flow;
    std::vector<std::uint8_t> pocket(flow.size(), 0);
    for (std::size_t i = 0; i < flow.size(); ++i) {
        if (flow[i] < trunk) {
            continue;
        }
        const int x = static_cast<int>(i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(res));
        for (int nz = std::max(z - reach, 0); nz <= std::min(z + reach, res - 1); ++nz) {
            for (int nx = std::max(x - reach, 0); nx <= std::min(x + reach, res - 1); ++nx) {
                if (is_dry_pocket(data, nx, nz, reach)) {
                    pocket[static_cast<std::size_t>(nz) * res + nx] = 1;
                }
            }
        }
    }
    return static_cast<int>(std::count(pocket.begin(), pocket.end(), std::uint8_t{1}));
}

// El río alóctono es una lámina continua y horizontal a lo ancho de su cauce:
// sin cortes de eje, sin lagos encajados y sin copiar la sección del lecho.
void check_continuous_trunk(const terrain::TerrainData& data) {
    constexpr int kSectionCells = 3; // ~30 m a cada lado del eje a 1024²
    const auto& hydro = data.hydrology;
    const float trunk = 0.5f * *std::max_element(hydro.flow.begin(), hydro.flow.end());
    const terrain::RiverRibbon ribbon = terrain::compute_river_ribbon(data);
    int cells = 0;
    int dry = 0;
    int cut = 0;
    int lake = 0;
    int ribboned = 0;
    std::vector<float> steps;
    for (std::size_t i = 0; i < hydro.flow.size(); ++i) {
        if (hydro.flow[i] < trunk) {
            continue;
        }
        ++cells;
        cut += has_receiver(data, i) ? 0 : 1;
        lake += hydro.lake[i];
        ribboned += ribbon.half_width_m[i] > 0.0f ? 1 : 0;
        if (std::isnan(hydro.water_level[i])) {
            ++dry;
            continue;
        }
        steps.push_back(section_step(data, i, kSectionCells));
    }
    ASSERT_FALSE(steps.empty());
    const float step = percentile(steps, 0.9f);
    std::printf("  canon: troncal de %d celdas, %d secas, %d sin receptora, %d de lago, "
                "%d con cinta; desnivel transversal p90 %.2f m\n",
                cells, dry, cut, lake, ribboned, step);
    const int pockets = count_dry_pockets(data, trunk, kSectionCells);
    std::printf("  canon: %d celdas secas dentro del troncal, %d barras\n", pockets,
                hydro.deposits.bars);
    EXPECT_LE(pockets, 5);
    EXPECT_LE(dry, 2);
    EXPECT_EQ(cut, 0);
    EXPECT_EQ(lake, 0);
    EXPECT_EQ(ribboned, 0);
    EXPECT_LT(step, 1.0f);
}

} // namespace

// Un solo test para el mundo a 1024²: ctest lanza cada test en su proceso y
// cada uno regeneraría el mundo (~8 s). Cada criterio va en su traza.
TEST(MundoCanyon, CumpleElContratoDeCanyonlands) {
    const terrain::TerrainData data = terrain::generate(canyon_config(kTestResolution));
    {
        SCOPED_TRACE("meseta >35 % bajo 10 grados y pared del 5 al 20 % sobre 50");
        check_plateau_and_walls(data);
    }
    {
        SCOPED_TRACE("desnivel meseta-fondo del cañón principal >= 400 m");
        check_canyon_depth(data);
    }
    {
        SCOPED_TRACE("río alóctono: entra y sale por bordes distintos con su caudal");
        check_exogenous_river(data);
    }
    {
        SCOPED_TRACE("río alóctono: lámina continua y horizontal a lo ancho");
        check_continuous_trunk(data);
    }
    {
        SCOPED_TRACE("histograma de cotas con al menos dos modas");
        check_stepped_relief(data);
    }
    {
        SCOPED_TRACE("sin lecho marino, marisma ni nieve");
        check_arid_materials(data);
    }
}
