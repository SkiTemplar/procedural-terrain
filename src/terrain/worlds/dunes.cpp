// Mundo «dunas»: mar de arena (erg) por transporte eólico.
//
// Dos capas: un sustrato rocoso de poco relieve que talla el LEM con un
// uplift débil (llanura de deflación con uadis fósiles) y la arena suelta que
// reparte el autómata de Werner (aeolian.h) con el régimen de viento del
// preset. La arena disponible varía en el espacio a baja frecuencia: donde
// escasea sobre la roca emergen barjanes; donde abunda, crestas continuas.

#include "terrain/worlds/dunes.h"

#include "terrain/lem.h"
#include "terrain/macro_priors.h"
#include "terrain/world_recipe.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <execution>
#include <limits>
#include <numeric>
#include <string>

namespace terrain {

namespace {

constexpr float kPi = 3.14159265f;
// Celda del autómata: la escala a la que el modelo de losas está calibrado
// (salto de 30 m, losa de 1 m). Independiente de la resolución pedida.
constexpr float kErgCellM = 10.0f;
constexpr int kErgMinRes = 64;
constexpr int kErgMaxRes = 1024;
constexpr int kErgSteps = 3000;
// Parámetros del autómata (Werner 1995 con saltos largos y depósito débil:
// longitud de saturación de ~150 m) más la aceleración del viento sobre la
// duna (altura sobre el entorno de 150 m y término de pendiente de 30 m),
// que tiende y erosiona entera la cara de barlovento.
constexpr float kHopM = 30.0f;
constexpr float kSlabM = 1.0f;
constexpr float kUnitM = 0.05f;
constexpr float kDepositOnSand = 0.2f;
constexpr float kDepositOnRock = 0.1f;
constexpr float kErodeProb = 0.25f;
constexpr float kErosionSpeedup = 0.06f; // 1/m
constexpr float kSpeedupSlopeM = 30.0f;
constexpr float kSpeedupRadiusM = 150.0f;
constexpr int kWindCycleSteps = 40;
// Fase final en calma: reptación que alisa la rugosidad de losa a escala de
// celda (artefacto de discretizar en losas de 1 m) sin tocar las caras de
// avalancha. El corte (~22°) se mide sobre la superficie suavizada: entre
// celdas vecinas congelaba los escalones sueltos del barlovento, que quedaban
// como manchas claras.
constexpr int kCalmSteps = 60;
constexpr float kCalmCreep = 0.15f;
constexpr float kCalmCreepMaxTan = 0.40f;
// Reposo de la arena seca (cara de avalancha). A resolución fina el límite
// por pares de vecinas deja caras de hasta 1.08 veces la tangente cuando la
// cara mira a 22.5° de la rejilla: medio grado menos las mantiene <= 34.5°.
constexpr float kReposeDeg = 33.0f;
constexpr float kFineReposeDeg = 32.5f;
// Resolución fina: borde de cresta reconstruido desde los flancos a una
// celda del autómata y relajación al reposo.
constexpr float kBrinkMaxFillM = 4.0f;
constexpr int kFineRelaxIters = 200;
// Arena en tránsito: por debajo de este espesor la arena forma un manto o
// regueros sobre la roca, no losas sueltas de una celda.
constexpr float kThinSandM = 2.0f;
constexpr int kThinSandPasses = 2;
// Disponibilidad de arena: suma de cosenos periódicos de número de onda 1-2
// (λ de 5-10 km) con amplitud relativa kSupplyAmp; mínimo kSupplyFloor.
constexpr float kSupplyAmp = 0.75f;
constexpr float kSupplyFloor = 0.08f;
constexpr float kSupplyJitter = 0.1f; // perturbación inicial por celda
// Sustrato: fracción mínima de uplift y escala de su modulación; celda del
// LEM del sustrato (el relieve de una llanura de deflación es de baja
// frecuencia: ~50 m bastan y cuestan 1/30 del grid macro).
constexpr float kBedUpliftFloor = 0.35f;
constexpr float kBedMassFreqPerKm = 0.12f;
constexpr float kSubstrateCellM = 50.0f;
constexpr int kSubstrateMinRes = 32;
constexpr int kSubstrateMaxRes = 256;
constexpr int kSubstrateLemIters = 150;
// Materiales: espesor desde el que la superficie es arena y pendiente del
// sustrato desde la que la roca no retiene pavimento de grava.
constexpr float kSandCoverM = 0.25f;
constexpr float kRockTan = 0.45f;

std::uint32_t mix32(std::uint32_t h) {
    h ^= h >> 16u;
    h *= 0x7FEB352Du;
    h ^= h >> 15u;
    h *= 0x846CA68Bu;
    h ^= h >> 16u;
    return h;
}

float hash01(std::uint32_t seed, std::uint32_t a) {
    return static_cast<float>(mix32(mix32(seed ^ 0xD1B54A32u) ^ a) >> 8u)
         * (1.0f / 16777216.0f);
}

std::size_t idx(int x, int z, int res) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
         + static_cast<std::size_t>(x);
}

std::vector<int> iota_rows(int res) {
    std::vector<int> rows(static_cast<std::size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    return rows;
}

// Remuestreo bilineal (sin sobreoscilación: para medir pendientes).
std::vector<float> resample_bilinear(const std::vector<float>& src, int src_res, int dst_res) {
    std::vector<float> out(static_cast<std::size_t>(dst_res) * static_cast<std::size_t>(dst_res));
    const float k = static_cast<float>(src_res - 1) / static_cast<float>(dst_res - 1);
    for (int z = 0; z < dst_res; ++z) {
        const float fz = static_cast<float>(z) * k;
        const int z0 = std::min(static_cast<int>(fz), src_res - 2);
        const float tz = fz - static_cast<float>(z0);
        for (int x = 0; x < dst_res; ++x) {
            const float fx = static_cast<float>(x) * k;
            const int x0 = std::min(static_cast<int>(fx), src_res - 2);
            const float tx = fx - static_cast<float>(x0);
            const float a = src[idx(x0, z0, src_res)] * (1.0f - tx) + src[idx(x0 + 1, z0, src_res)] * tx;
            const float b =
                src[idx(x0, z0 + 1, src_res)] * (1.0f - tx) + src[idx(x0 + 1, z0 + 1, src_res)] * tx;
            out[idx(x, z, dst_res)] = a * (1.0f - tz) + b * tz;
        }
    }
    return out;
}

// El autómata es periódico: le quita al sustrato la rampa que separa bordes
// opuestos (por filas y luego por columnas) para que el toro no tenga
// escalón. Es una inclinación de décimas de por mil sobre 10 km: no cambia
// la dinámica de la arena, que luego se apoya en el sustrato real.
std::vector<float> periodic_bedrock(std::vector<float> bed, int res) {
    const float inv = 1.0f / static_cast<float>(res - 1);
    for (int z = 0; z < res; ++z) {
        const float gap = bed[idx(res - 1, z, res)] - bed[idx(0, z, res)];
        for (int x = 0; x < res; ++x) {
            bed[idx(x, z, res)] -= gap * static_cast<float>(x) * inv;
        }
    }
    for (int x = 0; x < res; ++x) {
        const float gap = bed[idx(x, res - 1, res)] - bed[idx(x, 0, res)];
        for (int z = 0; z < res; ++z) {
            bed[idx(x, z, res)] -= gap * static_cast<float>(z) * inv;
        }
    }
    return bed;
}

// Arena inicial (unidades del autómata): manto de espesor medio `mean_m`
// modulado por una disponibilidad periódica de baja frecuencia (cosenos de
// número de onda 1-2 con fase y amplitud de la semilla) y un ±10 % por celda.
std::vector<std::int32_t> initial_sand(int res, float mean_m, std::uint32_t seed) {
    constexpr std::array<std::array<int, 2>, 8> kWaves{
        {{1, 0}, {0, 1}, {1, 1}, {1, -1}, {2, 0}, {0, 2}, {2, 1}, {1, 2}}};
    std::array<float, kWaves.size()> amp{};
    std::array<float, kWaves.size()> phase{};
    float norm = 0.0f;
    for (std::size_t k = 0; k < kWaves.size(); ++k) {
        amp[k] = hash01(seed, static_cast<std::uint32_t>(2 * k)) / static_cast<float>(1 + k / 4);
        phase[k] = 2.0f * kPi * hash01(seed, static_cast<std::uint32_t>(2 * k + 1));
        norm += amp[k] * amp[k];
    }
    const float scale = kSupplyAmp * std::sqrt(2.0f / std::max(norm, 1e-6f));
    std::vector<float> avail(static_cast<std::size_t>(res) * static_cast<std::size_t>(res));
    double total = 0.0;
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            float s = 0.0f;
            for (std::size_t k = 0; k < kWaves.size(); ++k) {
                const float arg = 2.0f * kPi
                    * static_cast<float>(kWaves[k][0] * x + kWaves[k][1] * z)
                    / static_cast<float>(res);
                s += amp[k] * std::cos(arg + phase[k]);
            }
            const float a = std::max(kSupplyFloor, 1.0f + scale * s);
            avail[idx(x, z, res)] = a;
            total += static_cast<double>(a);
        }
    }
    const float renorm = static_cast<float>(static_cast<double>(avail.size()) / total);
    std::vector<std::int32_t> sand(avail.size());
    for (std::size_t i = 0; i < sand.size(); ++i) {
        const float jitter = 1.0f + kSupplyJitter * (2.0f * hash01(seed ^ 0xA5A5u,
                                                                   static_cast<std::uint32_t>(i))
                                                     - 1.0f);
        sand[i] = static_cast<std::int32_t>(std::lround(mean_m * avail[i] * renorm * jitter / kUnitM));
    }
    return sand;
}

// Arena en tránsito (losas sueltas sobre la roca): por debajo de
// kThinSandM el espesor se reparte con sus vecinas (caja 3×3 periódica,
// conserva la masa) y queda como manto o reguero, no como granos de 1 m.
void spread_thin_sand(std::vector<float>& sand, int res) {
    std::vector<float> thin(sand.size());
    std::vector<float> blurred(sand.size());
    for (int pass = 0; pass < kThinSandPasses; ++pass) {
        for (std::size_t i = 0; i < sand.size(); ++i) {
            thin[i] = std::min(sand[i], kThinSandM);
        }
        for (int z = 0; z < res; ++z) {
            for (int x = 0; x < res; ++x) {
                float acc = 0.0f;
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        acc += thin[idx((x + dx + res) % res, (z + dz + res) % res, res)];
                    }
                }
                blurred[idx(x, z, res)] = acc / 9.0f;
            }
        }
        for (std::size_t i = 0; i < sand.size(); ++i) {
            sand[i] += blurred[i] - thin[i];
        }
    }
}

// Recorta al dominio visible el centro res² de un grid sres² con `margin`
// celdas por borde.
std::vector<float> crop_visible(const std::vector<float>& grid, int sres, int margin, int res) {
    std::vector<float> out(static_cast<std::size_t>(res) * static_cast<std::size_t>(res));
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            out[idx(x, z, res)] = grid[idx(x + margin, z + margin, sres)];
        }
    }
    return out;
}

struct Substrate {
    int res = 0;
    std::vector<float> height;    // m sobre el nivel de base
    std::vector<float> lithology; // 0 = dura … 1 = blanda
};

// Sustrato rocoso: LEM con uplift débil y nivel de base en el borde exterior
// del margen, con el mismo rumbo tectónico que el resto de mundos.
Substrate erg_substrate(const Noise& noise, const TerrainConfig& cfg) {
    const int res = std::clamp(static_cast<int>(std::lround(cfg.size_m / kSubstrateCellM)) + 1,
                               kSubstrateMinRes, kSubstrateMaxRes);
    const float cell = cfg.size_m / static_cast<float>(res - 1);
    const float theta = noise.fbm(glm::vec3{7.7f, 0.0f, 13.1f}, 1) * kPi;
    const PriorsContext ctx{noise, cfg, res, cell, glm::vec2{std::cos(theta), std::sin(theta)},
                            recipe_for(cfg.world).sim_margin};
    const MacroPriors pr = dunes_priors(ctx);
    const std::vector<float> h =
        run_lem(pr.uplift, pr.lithology, pr.res, cell, 2.0f * cfg.mountain_height_m,
                kSubstrateLemIters, glm::vec2{0.0f, 0.0f}, {}, nullptr, /*closed_border=*/true);
    return {res, crop_visible(h, pr.res, pr.margin, res),
            crop_visible(pr.lithology, pr.res, pr.margin, res)};
}

aeolian::WernerParams erg_params(const TerrainConfig& cfg, int res, float cell_m) {
    aeolian::WernerParams p;
    p.res = res;
    p.cell_m = cell_m;
    p.unit_m = kUnitM;
    p.slab_m = kSlabM;
    p.hop_m = kHopM;
    p.p_sand = kDepositOnSand;
    p.p_bare = kDepositOnRock;
    p.erode_prob = kErodeProb;
    p.shadow_deg = 15.0f;
    p.repose_deg = kReposeDeg;
    p.erosion_speedup = kErosionSpeedup;
    p.speedup_slope_m = kSpeedupSlopeM;
    p.speedup_radius_m = kSpeedupRadiusM;
    p.steps = kErgSteps;
    p.cycle_steps = kWindCycleSteps;
    p.seed = cfg.seed ^ 0x5EEDD00Du;
    p.modes = erg_wind_modes(cfg);
    return p;
}

// Lado del grid de ~10 m alineado con el mapa en el que se miden las formas.
int erg_res(const TerrainConfig& cfg) {
    return std::clamp(static_cast<int>(std::lround(cfg.size_m / kErgCellM)) + 1, kErgMinRes,
                      kErgMaxRes);
}

// Marco del autómata. El autómata de losas es anisótropo: un viento oblicuo
// a la rejilla organiza peor las dunas que uno alineado (los saltos y la
// sombra se discretizan en diagonal). Por eso corre sobre un cuadrado
// periódico girado para que el viento dominante sople a lo largo de su eje
// x; el cuadrado contiene el dominio visible y la arena se remuestrea luego
// a la rejilla del mapa. El segundo modo, si lo hay, queda oblicuo.
struct ErgFrame {
    int res = 0;
    float cell = kErgCellM;
    float cos_a = 1.0f;
    float sin_a = 0.0f;
    float half = 0.0f; // semilado del cuadrado girado (m)

    // Mundo (m) → coordenadas de celda del marco.
    [[nodiscard]] glm::vec2 to_cell(float wx, float wz) const {
        const float u = wx * cos_a + wz * sin_a;
        const float v = -wx * sin_a + wz * cos_a;
        return {(u + half) / cell - 0.5f, (v + half) / cell - 0.5f};
    }
    // Centro de la celda (i, j) del marco → mundo (m).
    [[nodiscard]] glm::vec2 to_world(int i, int j) const {
        const float u = (static_cast<float>(i) + 0.5f) * cell - half;
        const float v = (static_cast<float>(j) + 0.5f) * cell - half;
        return {u * cos_a - v * sin_a, u * sin_a + v * cos_a};
    }
    [[nodiscard]] aeolian::WindMode rotate(const aeolian::WindMode& m) const {
        return {m.to_x * cos_a + m.to_z * sin_a, -m.to_x * sin_a + m.to_z * cos_a, m.weight};
    }
};

ErgFrame make_frame(const TerrainConfig& cfg, const aeolian::WindMode& dominant) {
    ErgFrame f;
    const float len = std::max(std::hypot(dominant.to_x, dominant.to_z), 1e-6f);
    f.cos_a = dominant.to_x / len;
    f.sin_a = dominant.to_z / len;
    const float side = cfg.size_m * (std::abs(f.cos_a) + std::abs(f.sin_a));
    f.res = std::clamp(static_cast<int>(std::lround(side / kErgCellM)), kErgMinRes, kErgMaxRes);
    f.cell = side / static_cast<float>(f.res);
    f.half = 0.5f * side;
    return f;
}

// Muestreo bicúbico de un grid res² del mapa (dominio [-size/2, size/2]²)
// en coordenadas de mundo, recortado al dominio.
float sample_map(const std::vector<float>& grid, int res, float size_m, float wx, float wz) {
    const float k = static_cast<float>(res - 1) / size_m;
    const float fx = std::clamp((wx + 0.5f * size_m) * k, 0.0f, static_cast<float>(res - 1));
    const float fz = std::clamp((wz + 0.5f * size_m) * k, 0.0f, static_cast<float>(res - 1));
    return sample_bicubic(grid, res, fx, fz);
}

// Muestrea un grid del mapa (res², dominio de lado cfg.size_m) en las celdas
// del marco girado.
std::vector<float> sample_into_frame(const ErgFrame& frame, const std::vector<float>& grid,
                                     int grid_res, const TerrainConfig& cfg) {
    const int res = frame.res;
    std::vector<float> out(static_cast<std::size_t>(res) * static_cast<std::size_t>(res));
    const auto rows = iota_rows(res);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int j) {
        for (int i = 0; i < res; ++i) {
            const glm::vec2 w = frame.to_world(i, j);
            out[idx(i, j, res)] = sample_map(grid, grid_res, cfg.size_m, w.x, w.y);
        }
    });
    return out;
}

// Ejecuta el autómata sobre el marco girado desde la arena inicial units
// (unidades del autómata) y devuelve la arena (m).
std::vector<float> run_automaton(const ErgFrame& frame, std::vector<float> bedrock,
                                 std::vector<std::int32_t> units, const TerrainConfig& cfg) {
    const int res = frame.res;
    aeolian::WernerParams p = erg_params(cfg, res, frame.cell);
    for (aeolian::WindMode& m : p.modes) {
        m = frame.rotate(m);
    }
    const std::vector<float> bed = periodic_bedrock(std::move(bedrock), res);
    aeolian::run_werner(units, bed, p);
    aeolian::WernerParams calm = p;
    calm.erode_prob = 0.0f;
    calm.creep = kCalmCreep;
    calm.creep_max_tan = kCalmCreepMaxTan;
    calm.creep_smooth_gate = true;
    calm.steps = kCalmSteps;
    aeolian::run_werner(units, bed, calm);
    std::vector<float> sand(units.size());
    for (std::size_t i = 0; i < sand.size(); ++i) {
        sand[i] = kUnitM * static_cast<float>(units[i]);
    }
    spread_thin_sand(sand, res);
    return sand;
}

// Arena del autómata (m) sobre el marco girado, con el manto inicial del erg.
std::vector<float> simulate_sand(const ErgFrame& frame, const Substrate& sub,
                                 const TerrainConfig& cfg) {
    std::vector<std::int32_t> units = initial_sand(frame.res, cfg.sand_supply_m,
                                                   erg_params(cfg, frame.res, frame.cell).seed);
    return run_automaton(frame, sample_into_frame(frame, sub.height, sub.res, cfg),
                         std::move(units), cfg);
}

// Amplificación a la celda fina: la arena del marco (bicúbica, nunca
// negativa) sobre el sustrato ed (res², cota real), borde de cresta
// reconstruido con el último viento que sopló y relajación al reposo.
std::vector<float> amplify_sand(const ErgFrame& frame, const std::vector<float>& sand_frame,
                                const std::vector<float>& bed, int res,
                                const TerrainConfig& cfg) {
    const float cell = cfg.size_m / static_cast<float>(res - 1);
    std::vector<float> sand(bed.size());
    const auto rows = iota_rows(res);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const float wx = -0.5f * cfg.size_m + static_cast<float>(x) * cell;
            const float wz = -0.5f * cfg.size_m + static_cast<float>(z) * cell;
            const glm::vec2 c = frame.to_cell(wx, wz);
            const float hi = static_cast<float>(frame.res - 1);
            sand[idx(x, z, res)] = std::max(
                0.0f, sample_bicubic(sand_frame, frame.res, std::clamp(c.x, 0.0f, hi),
                                     std::clamp(c.y, 0.0f, hi)));
        }
    });
    const aeolian::WernerParams p = erg_params(cfg, frame.res, frame.cell);
    const aeolian::WindMode& last = p.modes[aeolian::active_mode(p, p.steps - 1)];
    const float repose_tan = std::tan(kFineReposeDeg * kPi / 180.0f);
    aeolian::sharpen_brinks(sand, bed, res, cell, last.to_x, last.to_z, frame.cell,
                            kBrinkMaxFillM);
    aeolian::relax_repose(sand, bed, res, cell, repose_tan, kFineRelaxIters);
    return sand;
}

} // namespace

std::vector<aeolian::WindMode> erg_wind_modes(const TerrainConfig& cfg) {
    // Rumbo brújula DE donde sopla → vector HACIA donde sopla en (x, z) del
    // mapa (N = −z, E = +x; misma convención que la rosa del oleaje).
    const auto toward = [](float from_deg, float weight) {
        const float a = from_deg * kPi / 180.0f;
        return aeolian::WindMode{-std::sin(a), std::cos(a), weight};
    };
    std::vector<aeolian::WindMode> modes{toward(cfg.wind_dir_deg, 1.0f)};
    if (cfg.wind2_weight > 0.0f) {
        modes.push_back(toward(cfg.wind2_dir_deg, cfg.wind2_weight));
    }
    return modes;
}

MacroPriors dunes_priors(const PriorsContext& ctx) {
    // Sustrato de cuenca sedimentaria: uplift débil y casi uniforme (masas
    // de ~8 km lo modulan) con el nivel de base en el borde exterior del
    // margen. El LEM, con la cota objetivo baja del preset, deja una
    // llanura suave con uadis poco hondos: el zócalo sobre el que corre la
    // arena.
    const int margin = std::max(
        1, static_cast<int>(std::lround(ctx.margin_frac * static_cast<float>(ctx.macro_res - 1))));
    const int sres = ctx.macro_res + 2 * margin;
    const std::size_t n = static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres);
    std::vector<float> uplift(n);
    std::vector<float> lithology(n);
    const auto rows = iota_rows(sres);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < sres; ++x) {
            const float wx = -ctx.cfg.size_m * 0.5f + static_cast<float>(x - margin) * ctx.macro_cell;
            const float wz = -ctx.cfg.size_m * 0.5f + static_cast<float>(z - margin) * ctx.macro_cell;
            const glm::vec3 p_km{wx / 1000.0f, 0.0f, wz / 1000.0f};
            const bool outlet = x == 0 || z == 0 || x == sres - 1 || z == sres - 1;
            const float mass = 0.5f + 0.5f * ctx.noise.fbm(p_km * kBedMassFreqPerKm
                                                               + glm::vec3{-23.1f, 0.0f, 9.7f},
                                                           2);
            uplift[idx(x, z, sres)] =
                outlet ? 0.0f : kBedUpliftFloor + (1.0f - kBedUpliftFloor) * mass;
            lithology[idx(x, z, sres)] = priors::lithology(ctx.noise, ctx.axis, p_km);
        }
    });
    return {sres, margin, std::move(uplift), std::move(lithology), {},
            std::vector<float>(static_cast<std::size_t>(ctx.macro_res) * ctx.macro_res, 0.0f)};
}

void build_erg_relief(TerrainData& data, const Noise& noise, const TerrainConfig& cfg) {
    Heightfield& hf = data.height;
    const int res = hf.resolution();
    Substrate sub = erg_substrate(noise, cfg);
    const std::vector<aeolian::WindMode> modes = erg_wind_modes(cfg);
    const ErgFrame frame = make_frame(cfg, modes.front());
    const std::vector<float> sand_frame = simulate_sand(frame, sub, cfg);

    // Amplificación: sustrato y arena por separado (la arena no puede ser
    // negativa), borde de cresta reconstruido con el último viento que sopló
    // y relajación al reposo a la celda fina.
    const float datum = cfg.sea_level + cfg.base_altitude_m;
    std::vector<float> bed(hf.data().size());
    const auto rows = iota_rows(res);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            bed[idx(x, z, res)] =
                datum + sample_map(sub.height, sub.res, cfg.size_m, hf.world_x(x), hf.world_z(z));
        }
    });
    std::vector<float> sand = amplify_sand(frame, sand_frame, bed, res, cfg);
    for (std::size_t i = 0; i < sand.size(); ++i) {
        hf.data()[i] = bed[i] + sand[i];
    }
    data.sand_m = std::move(sand);
    data.lithology = std::move(sub.lithology);
    data.litho_res = sub.res;
    float wx = 0.0f;
    float wz = 0.0f;
    for (const aeolian::WindMode& m : modes) {
        wx += m.to_x * m.weight;
        wz += m.to_z * m.weight;
    }
    const float len = std::sqrt(wx * wx + wz * wz);
    data.wind = len > 1e-4f ? glm::vec2{wx / len, wz / len} : glm::vec2{0.0f, 0.0f};
}

std::vector<float> settle_sand_on_relief(const TerrainConfig& cfg, const std::vector<float>& bed,
                                        const std::vector<float>& initial_sand_m) {
    const int res = static_cast<int>(std::lround(std::sqrt(static_cast<double>(bed.size()))));
    const std::vector<aeolian::WindMode> modes = erg_wind_modes(cfg);
    const ErgFrame frame = make_frame(cfg, modes.front());
    const std::vector<float> initial = sample_into_frame(frame, initial_sand_m, res, cfg);
    std::vector<std::int32_t> units(initial.size());
    for (std::size_t i = 0; i < units.size(); ++i) {
        units[i] = static_cast<std::int32_t>(std::lround(std::max(initial[i], 0.0f) / kUnitM));
    }
    const std::vector<float> sand_frame =
        run_automaton(frame, sample_into_frame(frame, bed, res, cfg), std::move(units), cfg);
    return amplify_sand(frame, sand_frame, bed, res, cfg);
}

void classify_erg_materials(TerrainData& data) {
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    if (data.sand_m.size() != hf.data().size()) {
        return;
    }
    const auto rows = iota_rows(res);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t i = idx(x, z, res);
            data.forest_density[i] = 0.0f;
            if (data.sand_m[i] >= kSandCoverM) {
                data.material[i] = Material::Sand;
                continue;
            }
            const glm::vec3 n = hf.normal_at(x, z);
            const float tan_b = std::sqrt(std::max(0.0f, 1.0f - n.y * n.y)) / std::max(n.y, 1e-3f);
            data.material[i] = tan_b > kRockTan ? Material::Rock : Material::Gravel;
        }
    });
}

aeolian::ErgMetrics measure_erg_world(const TerrainData& data) {
    const Heightfield& hf = data.height;
    if (data.sand_m.size() != hf.data().size()) {
        return {};
    }
    const TerrainConfig& cfg = data.config;
    const int res = erg_res(cfg);
    const float cell = cfg.size_m / static_cast<float>(res - 1);
    const int fine = hf.resolution();
    std::vector<float> fine_bed(hf.data().size());
    for (std::size_t i = 0; i < fine_bed.size(); ++i) {
        fine_bed[i] = hf.data()[i] - data.sand_m[i];
    }
    const std::vector<float> sand = resample_bilinear(data.sand_m, fine, res);
    const std::vector<float> bed = resample_bilinear(fine_bed, fine, res);
    return aeolian::measure_erg(sand, bed, res, cell, data.wind.x, data.wind.y);
}

std::string erg_report(const TerrainData& data) {
    const aeolian::ErgMetrics m = measure_erg_world(data);
    float bed_lo = std::numeric_limits<float>::max();
    float bed_hi = std::numeric_limits<float>::lowest();
    for (std::size_t i = 0; i < data.sand_m.size(); ++i) {
        const float b = data.height.data()[i] - data.sand_m[i];
        bed_lo = std::min(bed_lo, b);
        bed_hi = std::max(bed_hi, b);
    }
    char buf[640];
    std::snprintf(buf, sizeof(buf),
                  "erg: sustrato %.0f..%.0f m; ", static_cast<double>(bed_lo),
                  static_cast<double>(bed_hi));
    const std::size_t used = std::char_traits<char>::length(buf);
    std::snprintf(buf + used, sizeof(buf) - used,
                  "erg: arena %.0f %% del area (espesor medio %.1f m); pendiente de arena max "
                  "%.1f deg, cara de avalancha 30-34 deg %.1f %%, >35 deg %.2f %%\n"
                  "erg: sotavento media %.1f deg, barlovento media %.1f deg; altura de duna "
                  "p50 %.0f m p95 %.0f m; espaciado %.0f m\n",
                  100.0 * m.sand_area_frac, static_cast<double>(m.mean_sand_m),
                  static_cast<double>(m.max_sand_slope_deg), 100.0 * m.slip_face_frac,
                  100.0 * m.over_repose_frac, static_cast<double>(m.lee_mean_slope_deg),
                  static_cast<double>(m.stoss_mean_slope_deg),
                  static_cast<double>(m.dune_height_p50_m),
                  static_cast<double>(m.dune_height_p95_m), static_cast<double>(m.wavelength_m));
    return buf;
}

} // namespace terrain
