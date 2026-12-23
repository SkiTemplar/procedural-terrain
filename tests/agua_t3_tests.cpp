// Tests de T3 (agua): tiempo de viaje de la ola hasta la orilla (eikonal con
// la celeridad lineal) y cinta de los ríos sobre el eje suavizado. Mundos
// sintéticos pequeños: cada test aísla una propiedad física o geométrica.
#include "terrain/generator.h"
#include "terrain/river_ribbon.h"
#include "terrain/riverscape.h"
#include "terrain/shore_waves.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace {

constexpr float kPeriod = terrain::kShoreWavePeriodS;

// Integral de dx/c(h) a lo largo de un perfil de calado h(x) = slope·x.
float analytic_travel(float slope, float distance_m) {
    const int steps = 4000;
    const float dx = distance_m / static_cast<float>(steps);
    float t = 0.0f;
    for (int i = 0; i < steps; ++i) {
        const float x = (static_cast<float>(i) + 0.5f) * dx;
        t += dx / terrain::wave_celerity(slope * x, kPeriod);
    }
    return t;
}

} // namespace

TEST(OleajeCosta, CeleridadTieneLosLimitesDeAguasProfundasYSomeras) {
    const float deep = 9.81f * kPeriod / 6.2831853f;
    EXPECT_NEAR(terrain::wave_celerity(500.0f, kPeriod), deep, 0.02f * deep);
    const float shallow = std::sqrt(9.81f * 0.2f);
    EXPECT_NEAR(terrain::wave_celerity(0.2f, kPeriod), shallow, 0.03f * shallow);
    // Monótona: la ola se frena al subir el fondo.
    EXPECT_LT(terrain::wave_celerity(1.0f, kPeriod), terrain::wave_celerity(4.0f, kPeriod));
}

TEST(OleajeCosta, ElFondoCoincideConElTerrenoEnElCentroDeCadaTexel) {
    // Pared de 45-55 grados en las dos direcciones: el shader lee el texel i en
    // u = (i + 0.5) / res, y un desfase de una celda ya son metros de cota (la
    // lámina de lavado trepaba por la pared del fiordo como un zócalo blanco).
    constexpr int kSrcRes = 257;
    constexpr int kTexRes = 128;
    constexpr float kSizeM = 640.0f;
    terrain::TerrainData data;
    data.height = terrain::Heightfield(kSrcRes, kSizeM);
    data.config.sea_level = 0.0f;
    const auto wall = [](float x, float z) { return 1.0f * x - 0.7f * z + 3.0f; };
    for (int z = 0; z < kSrcRes; ++z) {
        for (int x = 0; x < kSrcRes; ++x) {
            data.height.data()[static_cast<std::size_t>(z) * kSrcRes + x] =
                wall(data.height.world_x(x), data.height.world_z(z));
        }
    }
    const terrain::SeabedField field = terrain::compute_seabed_field(data, kTexRes);
    float worst = 0.0f;
    for (int z = 0; z < kTexRes; ++z) {
        for (int x = 0; x < kTexRes; ++x) {
            const float wx = ((static_cast<float>(x) + 0.5f) / kTexRes - 0.5f) * kSizeM;
            const float wz = ((static_cast<float>(z) + 0.5f) / kTexRes - 0.5f) * kSizeM;
            const float depth = field.depth_m[static_cast<std::size_t>(z) * kTexRes + x];
            worst = std::max(worst, std::abs(-depth - wall(wx, wz)));
        }
    }
    EXPECT_LT(worst, 0.01f) << "cota de la textura desplazada respecto al relieve";
}

TEST(OleajeCosta, TiempoDeViajeEnPlayaPlanaSigueLaIntegralDeLaCeleridad) {
    // Playa recta: tierra en x < 20, fondo con pendiente 1:30 mar adentro.
    constexpr int kRes = 128;
    constexpr float kCellM = 4.0f;
    constexpr float kSlope = 1.0f / 30.0f;
    std::vector<float> depth(static_cast<std::size_t>(kRes) * kRes);
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            depth[static_cast<std::size_t>(z) * kRes + x] =
                kSlope * kCellM * (static_cast<float>(x) - 20.0f);
        }
    }
    const std::vector<float> tau = terrain::wave_travel_time(depth, kRes, kCellM, kPeriod);
    const int z = kRes / 2;
    EXPECT_FLOAT_EQ(tau[static_cast<std::size_t>(z) * kRes + 10], 0.0f) << "tierra";
    float prev = 0.0f;
    for (int x = 21; x < 60; ++x) {
        const float t = tau[static_cast<std::size_t>(z) * kRes + x];
        if (t >= terrain::kShoreTravelCapS) {
            break; // más allá del tope manda el mar abierto
        }
        EXPECT_GT(t, prev) << "τ crece mar adentro en x = " << x;
        prev = t;
    }
    EXPECT_GT(prev, 20.0f) << "el tope cortó demasiado cerca de la orilla";
    for (const int x : {30, 45, 60}) {
        const float d = kCellM * static_cast<float>(x - 20);
        const float expected = analytic_travel(kSlope, d);
        const float got = tau[static_cast<std::size_t>(z) * kRes + x];
        if (expected < terrain::kShoreTravelCapS) {
            EXPECT_NEAR(got, expected, 0.08f * expected) << "x = " << x;
        }
    }
}

TEST(OleajeCosta, FrentesAlrededorDeUnIsloteSonCircularesYSeAcotan) {
    // Islote redondo en un fondo de 4 m: las isócronas deben ser círculos
    // (vecindad de 16 sin sesgo de rejilla) y el mar lejano queda en el tope.
    constexpr int kRes = 160;
    constexpr float kCellM = 3.0f;
    constexpr float kRadius = 10.0f; // celdas
    const float c = kRes * 0.5f;
    std::vector<float> depth(static_cast<std::size_t>(kRes) * kRes, 4.0f);
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            const float r = std::hypot(static_cast<float>(x) - c, static_cast<float>(z) - c);
            if (r < kRadius) {
                depth[static_cast<std::size_t>(z) * kRes + x] = -1.0f;
            }
        }
    }
    const std::vector<float> tau = terrain::wave_travel_time(depth, kRes, kCellM, kPeriod);
    const float ring = kRadius + 25.0f;
    float lo = std::numeric_limits<float>::max();
    float hi = 0.0f;
    for (int a = 0; a < 32; ++a) {
        const float ang = 6.2831853f * static_cast<float>(a) / 32.0f;
        const int x = static_cast<int>(std::lround(c + ring * std::cos(ang)));
        const int z = static_cast<int>(std::lround(c + ring * std::sin(ang)));
        const float t = tau[static_cast<std::size_t>(z) * kRes + x];
        lo = std::min(lo, t);
        hi = std::max(hi, t);
    }
    EXPECT_LT((hi - lo) / hi, 0.06f) << "anisotropía de los frentes: " << lo << " .. " << hi;
    const float expected = 25.0f * kCellM / terrain::wave_celerity(4.0f, kPeriod);
    EXPECT_NEAR(0.5f * (lo + hi), expected, 0.1f * expected);
    EXPECT_FLOAT_EQ(tau[0], terrain::kShoreTravelCapS) << "mar abierto fuera del tope";
}

namespace {

// Río en escalera D8 a lo largo de la recta z = 40 + x/2 (pasos ortogonal +
// diagonal alternos), con lámina en un disco de una celda alrededor de cada
// celda de eje y caudal creciente aguas abajo (+x).
terrain::TerrainData staircase_river() {
    constexpr int kRes = 96;
    terrain::TerrainData data;
    data.height = terrain::Heightfield(kRes, 2.5f * static_cast<float>(kRes - 1));
    data.config.sea_level = -50.0f;
    // Umbral escalado a 96²: ~17.6 celdas; solo el eje (caudal ≥ 1000) es río.
    data.config.river_flow_threshold = 2000.0f;
    const auto n = static_cast<std::size_t>(kRes) * kRes;
    auto& hydro = data.hydrology;
    hydro.water_level.assign(n, std::numeric_limits<float>::quiet_NaN());
    hydro.flow.assign(n, 1.0f);
    hydro.lake.assign(n, 0);
    hydro.whitewater.assign(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        data.height.data()[i] = 10.0f;
    }
    for (int x = 4; x < kRes - 4; ++x) {
        const int z = 20 + (x + 1) / 2;
        const float level = 8.0f - 0.01f * static_cast<float>(x);
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const std::size_t j = static_cast<std::size_t>(z + dz) * kRes + (x + dx);
                hydro.water_level[j] = std::isnan(hydro.water_level[j])
                    ? level : std::min(hydro.water_level[j], level);
                data.height.data()[j] = std::min(data.height.data()[j], level - 0.5f);
            }
        }
        hydro.flow[static_cast<std::size_t>(z) * kRes + x] = 1000.0f + 100.0f * static_cast<float>(x);
    }
    return data;
}

} // namespace

TEST(CintaRio, ElEjeSuavizadoBorraElZigzagDeLaRejilla) {
    const terrain::TerrainData data = staircase_river();
    const terrain::RiverRibbon ribbon = terrain::compute_river_ribbon(data);
    const int res = data.height.resolution();
    const float cell = data.height.cell_size();
    // Distancia de cada celda de eje a la recta media z = 20.25 + x/2 frente
    // a su desvío respecto al eje suavizado: si el suavizado ha borrado el
    // zigzag, el eje es esa recta y los dos valores coinciden.
    float worst = 0.0f;
    float raw_worst = 0.0f;
    for (int x = 20; x < res - 20; ++x) {
        const int z = 20 + (x + 1) / 2;
        const std::size_t i = static_cast<std::size_t>(z) * res + x;
        ASSERT_GT(ribbon.half_width_m[i], 0.0f) << "celda de eje sin cinta en x = " << x;
        const float ideal = (static_cast<float>(z) - (20.25f + 0.5f * static_cast<float>(x)))
                          / std::sqrt(1.25f) * cell;
        raw_worst = std::max(raw_worst, std::abs(ideal));
        worst = std::max(worst, std::abs(std::abs(ribbon.lateral_m[i]) - std::abs(ideal)));
    }
    EXPECT_GT(raw_worst, 0.2f * cell) << "el caso no tiene zigzag";
    EXPECT_LT(worst, 0.06f * cell) << "el eje suavizado no sigue la recta del cauce";
}

TEST(CintaRio, LagosYCeldasSecasNoLlevanCinta) {
    terrain::TerrainData data = staircase_river();
    const int res = data.height.resolution();
    const std::size_t lake_cell = static_cast<std::size_t>(70) * res + 10;
    data.hydrology.water_level[lake_cell] = 9.0f;
    data.hydrology.lake[lake_cell] = 1;
    const terrain::RiverRibbon ribbon = terrain::compute_river_ribbon(data);
    EXPECT_FLOAT_EQ(ribbon.half_width_m[lake_cell], 0.0f);
    EXPECT_FLOAT_EQ(ribbon.half_width_m[static_cast<std::size_t>(5) * res + 80], 0.0f);
    // La cinta nunca pasa del semiancho tallado (una celda como mínimo).
    for (const float w : ribbon.half_width_m) {
        EXPECT_LE(w, std::max(data.height.cell_size(), 1.0f) * 0.95f + 1e-4f);
    }
}

namespace {

using GridPath = std::vector<glm::ivec2>;

constexpr int kBendRes = 64;

// Agua en un disco de dos celdas alrededor de cada celda del camino y caudal
// que crece un paso de celda, como lo acumula el D8.
void add_river(terrain::TerrainData& data, const GridPath& path, float first_flow) {
    auto& hydro = data.hydrology;
    float flow = first_flow;
    for (const glm::ivec2 p : path) {
        for (int dz = -2; dz <= 2; ++dz) {
            for (int dx = -2; dx <= 2; ++dx) {
                hydro.water_level[static_cast<std::size_t>(p.y + dz) * kBendRes
                                  + static_cast<std::size_t>(p.x + dx)] = 8.0f;
            }
        }
        hydro.flow[static_cast<std::size_t>(p.y) * kBendRes + static_cast<std::size_t>(p.x)] =
            flow;
        flow += 1.0f;
    }
}

// Cauce con curvas en ángulo recto (la celda de antes de la esquina toca a la
// de después en diagonal) y un afluente que entra en mitad de un tramo.
GridPath bent_path() {
    GridPath path;
    for (int x = 10; x <= 24; ++x) path.push_back({x, 20});
    for (int z = 21; z <= 32; ++z) path.push_back({24, z});
    for (int x = 25; x <= 40; ++x) path.push_back({x, 32});
    for (int z = 31; z >= 18; --z) path.push_back({40, z});
    for (int x = 41; x <= 54; ++x) path.push_back({x, 18});
    return path;
}

GridPath tributary_path() {
    GridPath path;
    for (int z = 48; z >= 33; --z) path.push_back({32, z});
    return path;
}

terrain::TerrainData bent_river() {
    terrain::TerrainData data;
    data.height = terrain::Heightfield(kBendRes, 2.5f * static_cast<float>(kBendRes - 1));
    data.config.sea_level = -50.0f;
    data.config.river_flow_threshold = 25600.0f; // 100 celdas a 64²
    const auto n = static_cast<std::size_t>(kBendRes) * kBendRes;
    std::fill(data.height.data().begin(), data.height.data().end(), 7.0f);
    data.hydrology.water_level.assign(n, std::numeric_limits<float>::quiet_NaN());
    data.hydrology.flow.assign(n, 1.0f);
    data.hydrology.lake.assign(n, 0);
    data.hydrology.whitewater.assign(n, 0);
    add_river(data, tributary_path(), 200.0f);
    add_river(data, bent_path(), 5000.0f);
    return data;
}

// Eje suavizado del cauce, con la cadena correcta por construcción (en celdas).
std::vector<glm::vec2> smoothed(const GridPath& path) {
    std::vector<glm::vec2> p(path.begin(), path.end());
    for (int pass = 0; pass < terrain::kRibbonSmoothPasses; ++pass) {
        std::vector<glm::vec2> next = p;
        for (std::size_t k = 1; k + 1 < p.size(); ++k) {
            const glm::vec2 origin(path[k]);
            const glm::vec2 shift = 0.25f * p[k - 1] + 0.5f * p[k] + 0.25f * p[k + 1] - origin;
            const float len = glm::length(shift);
            const float keep = len > terrain::kRibbonMaxShift ? terrain::kRibbonMaxShift / len
                                                              : 1.0f;
            next[k] = origin + keep * shift;
        }
        p = std::move(next);
    }
    return p;
}

float lateral_at(const terrain::RiverRibbon& ribbon, glm::vec2 p) {
    const int x = static_cast<int>(p.x);
    const int z = static_cast<int>(p.y);
    const auto at = [&](int cx, int cz) {
        return ribbon.lateral_m[static_cast<std::size_t>(cz) * kBendRes
                                + static_cast<std::size_t>(cx)];
    };
    const glm::vec2 f = p - glm::vec2(x, z);
    return glm::mix(glm::mix(at(x, z), at(x + 1, z), f.x),
                    glm::mix(at(x, z + 1), at(x + 1, z + 1), f.x), f.y);
}

} // namespace

// En una curva cerrada la cinta se cortaba: el eje atajaba la esquina y la
// celda saltada, sin donante, medía su desvío contra otro tramo.
TEST(CintaRio, ElEjeNoSeCortaEnCurvasCerradasNiConfluencias) {
    const terrain::TerrainData data = bent_river();
    const terrain::RiverRibbon ribbon = terrain::compute_river_ribbon(data);
    constexpr float kMaxLateralM = 1.5f;
    const std::vector<glm::vec2> axis = smoothed(bent_path());
    for (std::size_t k = 0; k < axis.size(); ++k) {
        EXPECT_LT(std::abs(lateral_at(ribbon, axis[k])), kMaxLateralM)
            << "eje en (" << axis[k].x << ", " << axis[k].y << ")";
    }
    // El afluente se mide en sus celdas, no en su eje: vale el desplazamiento
    // que el suavizado admite.
    const float max_shift_m = terrain::kRibbonMaxShift * data.height.cell_size();
    for (const glm::ivec2 p : tributary_path()) {
        const std::size_t i = static_cast<std::size_t>(p.y) * kBendRes
                            + static_cast<std::size_t>(p.x);
        EXPECT_GT(ribbon.half_width_m[i], 0.0f) << "afluente sin cinta en z = " << p.y;
        EXPECT_LE(std::abs(ribbon.lateral_m[i]), max_shift_m) << "afluente en z = " << p.y;
    }
}

// Un río grande de pendiente suave (0.4 %) ya es monótono: la pasada no debe
// tocarlo. Con la caída mínima de los arroyos lo hundía 1 cm más por celda.
TEST(RioAloctono, LaMonotoniaNoHundeUnCauceDePendienteSuave) {
    constexpr int kRes = 128;
    constexpr float kDropPerCell = 0.01f;
    terrain::Heightfield hf(kRes, 2.5f * static_cast<float>(kRes - 1));
    const auto n = hf.data().size();
    terrain::Hydrology hydro;
    hydro.flow.assign(n, 1.0f);
    hydro.lake.assign(n, 0);
    std::vector<std::size_t> order;
    std::vector<std::size_t> downstream(n, terrain::kNoDownstream);
    const std::size_t row = static_cast<std::size_t>(kRes / 2) * kRes;
    for (std::size_t x = 0; x < kRes; ++x) {
        hf.data()[row + x] = 100.0f - kDropPerCell * static_cast<float>(x);
        hydro.flow[row + x] = 1.0e8f;
        order.push_back(row + x);
        if (x + 1 < kRes) {
            downstream[row + x] = row + x + 1;
        }
    }
    const std::vector<float> before = hf.data();
    terrain::enforce_monotone_beds(hf, hydro, order, downstream, 100.0f, 0.0f,
                                   /*trunk_flow=*/1.0e7f);
    EXPECT_EQ(hf.data(), before);
}
