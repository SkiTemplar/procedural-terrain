// Mundo «marte»: recorte de 10×10 km de la superficie marciana.
//
// Nada se dibuja: el relieve sale de cuatro épocas simuladas en orden
// geológico, cada una con el motor que ya resuelve ese proceso.
//  1. Bombardeo antiguo (impacts.h, el motor de la Luna) sobre una corteza
//     plana: función de producción y cronología de Neukum con el flujo
//     concentrado en el Noeico. La difusión topográfica es mucho más rápida
//     que en la Luna (hay atmósfera, viento y polvo), así que los cráteres de
//     menos de ~200 m no llegan al presente y los demás quedan degradados.
//  2. Época fluvial: el LEM con estratos y aporte exterior del mundo «cañón»
//     talla un cañón en la serie basáltica y sedimentaria de la corteza. El
//     LEM maneja los lagos rellenando toda depresión, así que no puede
//     conservar cráteres cerrados: su cráteres se superponen después y
//     sobreviven donde la incisión fue somera (las interfluvias), no donde el
//     agua bajó cientos de metros. Los cráteres cerrados que quedan se
//     rellenan en parte con sedimento y polvo hasta su punto de rebose.
//  3. Impactos posteriores (Hespérico y Amazónico) sobre el relieve ya
//     tallado: caen sobre el fondo y las paredes del cañón, con su propia
//     degradación (apply_mars_late_impacts).
//  4. Época eólica actual: el autómata de las dunas reparte la poca arena
//     basáltica que hay, atrapada en las depresiones (deposit_mars_sand).

#include "terrain/worlds/mars.h"

#include "terrain/lake_fill.h"
#include "terrain/macro_priors.h"
#include "terrain/world_recipe.h"
#include "terrain/worlds/dunes.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <execution>
#include <numeric>

namespace terrain {

namespace {

using impacts::Impact;

// Edad de la corteza del recorte (Ga): terreno del Noeico tardío, con las
// cuencas gigantes ya formadas fuera de él.
constexpr float kSurfaceAgeGa = 3.8f;
// N(>1 km) de toda la historia por km² (llanura Hespérica sobre corteza
// Noeica; la corteza saturada de las tierras altas es unas diez veces mayor)
// y pendientes acumuladas por tramos (Hartmann 2005).
constexpr double kN1PerKm2 = 0.06;
constexpr double kKneeM = 1000.0;
constexpr double kSlopeSmall = 3.0;
constexpr double kSlopeLarge = 2.0;
// Menor cráter que resuelve la malla fina (dos celdas) y mayor que se
// considera: una cuenca de más de 8 km con sus paredes de cientos de metros
// sería el paisaje entero, no un rasgo del recorte.
constexpr float kMinCraterCells = 2.0f;
constexpr float kMaxDiameterM = 8000.0f;
// Difusividad topográfica actual (m²/Myr, impacts::degradation_dose_m2):
// Fassett y Thomson miden 5.5 en la Luna con toda la jardinería incluida; en
// Marte el viento, el polvo y la escorrentía ocasional la multiplican y
// ritman la degradación de los cráteres noeicos (Craddock y Howard 2002).
constexpr float kDiffusivityM2PerMyr = 0.8f;
constexpr float kEraseRatio = 0.6f;
// Tiempo (Myr) que el canchal lleva reptando desde los últimos
// desprendimientos.
constexpr float kTalusAgeMyr = 50.0f;
// Épocas de degradación (de igual flujo de impactos cada una).
constexpr int kEarlyEpochs = 12;
constexpr int kLateEpochs = 6;
// La última época de igual flujo dura casi 1 Ga, y cada impacto recibe la
// dosis entera de la suya: un cráter de 10 Myr quedaría tan borrado como uno
// de 900. Se parte en mitades hasta esta edad (Ga) para que ningún cráter
// joven reciba más del doble de la degradación que le toca.
constexpr double kFreshestEpochGa = 0.01;
// Menor fracción de cuenco que se distingue: evita el logaritmo de 0.
constexpr double kMinBowlLeft = 1e-6;
// En el grid macro un cráter necesita al menos esta anchura (celdas) para
// ser algo más que ruido de una celda.
constexpr float kMacroMinCraterCells = 3.0f;
// Incisión (m) bajo la cual los cráteres previos sobreviven enteros y sobre
// la cual quedan borrados: el agua que baja decenas de metros destruye el
// cráter que atraviesa.
constexpr float kKeepCraterBelowM = 8.0f;
constexpr float kLoseCraterAboveM = 80.0f;
// Fracción del hueco hasta el punto de rebose que el sedimento y el polvo
// han rellenado en los cráteres cerrados que sobreviven al cañón.
constexpr float kDustFillFrac = 0.55f;
// Aporte exterior relativo al del cañón terrestre (3e9 m²): un valle de
// desbordamiento marciano es un canal efímero, no un río perenne.
constexpr float kOverflowScale = 0.5f;
constexpr int kLemIterations = 150; // las mismas que el generador

// Serie de la corteza (de techo a muro): una colada basáltica dura que forma
// la meseta y su cantil, tobas y arcillas blandas, depósitos estratificados
// claros (sulfatos) y basaltos noeicos masivos. Espesores en m, litología
// 0 = dura … 1 = blanda y resistencia relativa a talus_slope.
constexpr std::array kColumn{
    Stratum{70.0f, 0.05f, 3.5f, {0.30f, 0.22f, 0.18f}, 11.0f, 0.10f}, // colada basáltica hespérica
    Stratum{90.0f, 0.90f, 0.70f, {0.58f, 0.36f, 0.25f}, 4.0f, 0.12f},  // toba y polvo cementado, ocre
    Stratum{60.0f, 0.60f, 1.40f, {0.72f, 0.55f, 0.43f}, 3.0f, 0.14f},  // depósito claro estratificado
    Stratum{110.0f, 0.10f, 3.00f, {0.32f, 0.25f, 0.21f}, 14.0f, 0.10f}, // basaltos noeicos
    Stratum{80.0f, 0.85f, 0.75f, {0.52f, 0.33f, 0.25f}, 5.0f, 0.12f},  // arcillas y megabrecha
    Stratum{140.0f, 0.15f, 2.50f, {0.29f, 0.23f, 0.21f}, 16.0f, 0.10f}, // basalto masivo
    Stratum{400.0f, 0.50f, 1.60f, {0.43f, 0.30f, 0.24f}, 7.0f, 0.12f}, // corteza fracturada
};
constexpr float kThicknessJitter = 0.20f;

// Disponibilidad de arena: escala del campo (por km), umbrales del ruido que
// la deja en parches y profundidad (m) de la depresión desde la que atrapa.
constexpr float kSandFieldFreqPerKm = 0.30f;
constexpr float kSandAvailLo = 0.58f;
constexpr float kSandAvailHi = 0.80f;
constexpr float kTrapMinDepthM = 3.0f;
constexpr float kTrapFullDepthM = 14.0f;
// Radio (m) del entorno con el que se mide la depresión, fracción del hueco
// que la arena inicial llena y espesor máximo (m) de la arena inicial.
constexpr float kTrapRadiusM = 500.0f;
constexpr float kSandFillFrac = 0.10f;
constexpr float kInitialSandMaxM = 4.0f;
constexpr int kTrapGridMin = 64;
constexpr int kTrapGridMax = 512;
// Albedo normal del polvo brillante, del basalto sin polvo y de la arena
// basáltica; escala de tiempo (Ga) con que el polvo cubre la superficie
// recién excavada y pendiente (tan) desde la que no se retiene.
constexpr float kDustAlbedo = 0.26f;
constexpr float kBasaltAlbedo = 0.11f;
constexpr float kSandAlbedo = 0.085f;
constexpr float kDustSettleGa = 0.15f;
constexpr float kDustShedTanLo = 0.35f;
constexpr float kDustShedTanHi = 0.70f;
constexpr int kAlbedoMaxRes = 2048;
constexpr float kSandCoverM = 0.25f; // espesor desde el que la arena es lo que se ve

float smoothstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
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

std::vector<Stratum> mars_column(const Noise& noise) {
    std::vector<Stratum> layers(kColumn.begin(), kColumn.end());
    for (std::size_t k = 0; k < layers.size(); ++k) {
        const float j = std::clamp(
            noise.fbm(glm::vec3{29.3f + 5.3f * static_cast<float>(k), 0.0f, -11.7f}, 1) * 1.6f,
            -1.0f, 1.0f);
        layers[k].thickness_m *= 1.0f + kThicknessJitter * j;
    }
    return layers;
}

// Edades frontera de `epochs` épocas de igual flujo de impactos entre dos
// edades (del más viejo al presente), ambas incluidas.
std::vector<double> epoch_ages(double from_ga, double to_ga, int epochs) {
    const double n_from = impacts::neukum_n1(from_ga);
    const double n_to = impacts::neukum_n1(to_ga);
    std::vector<double> ages{from_ga};
    for (int e = 1; e < epochs; ++e) {
        const double n = n_from + (n_to - n_from) * static_cast<double>(e) / epochs;
        ages.push_back(impacts::neukum_age(n, from_ga));
    }
    ages.push_back(to_ga);
    return ages;
}

// Épocas de los impactos posteriores al cañón: las de igual flujo más las
// mitades sucesivas de la última.
std::vector<double> late_epoch_ages() {
    std::vector<double> ages = epoch_ages(kMarsFluvialEndGa, 0.0, kLateEpochs);
    ages.pop_back();
    while (ages.back() > kFreshestEpochGa) {
        ages.push_back(0.5 * ages.back());
    }
    ages.push_back(0.0);
    return ages;
}

// Fracción de la profundidad de un cuenco parabólico que queda en su centro
// tras una dosis de difusión (convolución exacta con la gaussiana 2·dosis).
double bowl_left(double diameter_m, double dose_m2) {
    const double u = 0.25 * diameter_m * diameter_m / (4.0 * std::max(dose_m2, 1e-9));
    return std::max(kMinBowlLeft, 1.0 + std::expm1(-u) / u);
}

// Impactos con la edad de exposición que les corresponde en superficie: el
// material que rellena un cuenco al degradarse es polvo y regolito maduro,
// así que el basalto a la vista mengua con la profundidad perdida. En la
// ley exponencial del polvo eso equivale a sumar τ·ln(1/fracción) a la edad.
std::vector<Impact> age_by_infill(std::span<const Impact> batch, double dose_m2) {
    std::vector<Impact> out(batch.begin(), batch.end());
    for (Impact& imp : out) {
        const double infill = -std::log(bowl_left(imp.diameter_m, dose_m2));
        imp.age_ga = std::min(kSurfaceAgeGa,
                              imp.age_ga + kDustSettleGa * static_cast<float>(infill));
    }
    return out;
}

// Época a época: los impactos de su intervalo y después la difusión de la
// dosis de la época. La última época toma todos los impactos que queden.
void run_period(impacts::Surface& s, std::span<const Impact> history,
                const std::vector<double>& ages) {
    std::size_t next = 0;
    for (std::size_t e = 1; e < ages.size(); ++e) {
        const std::size_t first = next;
        const double end_age = e + 1 == ages.size() ? -1.0 : ages[e];
        while (next < history.size() && history[next].age_ga > end_age) {
            ++next;
        }
        const std::span<const Impact> batch = history.subspan(first, next - first);
        const double dose_to_now = impacts::degradation_dose_m2(ages[e - 1], kDiffusivityM2PerMyr);
        if (s.exposure_age.empty()) {
            impacts::apply_batch(s, batch);
        } else {
            impacts::apply_batch(s, age_by_infill(batch, dose_to_now));
        }
        const double dose =
            dose_to_now - impacts::degradation_dose_m2(ages[e], kDiffusivityM2PerMyr);
        impacts::diffuse(s.height, s.res, s.cell_m, static_cast<float>(dose));
    }
}

// Relieve de los impactos anteriores al cañón sobre el grid simulado (m
// sobre la corteza plana), con los cráteres ya degradados.
std::vector<float> early_cratering(const PriorsContext& ctx, int sres, int margin,
                                   const std::vector<Impact>& early) {
    std::vector<float> h(static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres), 0.0f);
    const float origin = -0.5f * ctx.cfg.size_m - static_cast<float>(margin) * ctx.macro_cell;
    impacts::Surface s{sres, ctx.macro_cell, origin, h, {}, {}};
    std::vector<Impact> resolved;
    for (const Impact& imp : early) {
        if (imp.diameter_m >= kMacroMinCraterCells * ctx.macro_cell) {
            resolved.push_back(imp);
        }
    }
    run_period(s, resolved, epoch_ages(kSurfaceAgeGa, kMarsFluvialEndGa, kEarlyEpochs));
    return h;
}

// Superpone el relieve de los cráteres anteriores al del LEM: sobrevive donde
// la incisión del agua (cota de la roca sin erosionar menos la del LEM) fue
// somera, y el hueco cerrado que queda se rellena en parte hasta su rebose.
void superpose_craters(std::vector<float>& lem, const std::vector<float>& craters,
                       const MacroPriors& p, float uplift_total_m) {
    const std::size_t n = lem.size();
    for (std::size_t i = 0; i < n; ++i) {
        const float unincised = p.lem.initial_m[i] + uplift_total_m * p.uplift[i];
        const float incision = std::max(0.0f, unincised - lem[i]);
        lem[i] += craters[i] * (1.0f - smoothstep(kKeepCraterBelowM, kLoseCraterAboveM, incision));
    }
    std::vector<float> spill(lem);
    fill_pits(spill, p.res);
    for (std::size_t i = 0; i < n; ++i) {
        lem[i] += kDustFillFrac * (spill[i] - lem[i]);
    }
}

// Media móvil separable de radio r celdas con bordes recortados.
void box_blur(std::vector<float>& f, int res, int r) {
    std::vector<float> tmp(f.size());
    const auto pass = [&](const std::vector<float>& src, std::vector<float>& dst, bool along_x) {
        const auto rows = iota_rows(res);
        std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int line) {
            for (int k = 0; k < res; ++k) {
                const int lo = std::max(0, k - r);
                const int hi = std::min(res - 1, k + r);
                double acc = 0.0;
                for (int j = lo; j <= hi; ++j) {
                    acc += static_cast<double>(along_x ? src[idx(j, line, res)]
                                                       : src[idx(line, j, res)]);
                }
                const float mean = static_cast<float>(acc / static_cast<double>(hi - lo + 1));
                (along_x ? dst[idx(k, line, res)] : dst[idx(line, k, res)]) = mean;
            }
        });
    };
    pass(f, tmp, true);
    pass(tmp, f, false);
}

// Arena inicial (m, grid fino): se acumula donde el relieve queda por debajo
// de su entorno (fondos de cráter y de cañón) en parches de disponibilidad
// de baja frecuencia: ni todos los cráteres ni todo el cañón tienen arena.
std::vector<float> trapped_sand(const TerrainData& data, const TerrainConfig& cfg) {
    const Heightfield& hf = data.height;
    const int g = std::clamp(hf.resolution() / 8, kTrapGridMin, kTrapGridMax);
    const float cell = hf.size() / static_cast<float>(g - 1);
    std::vector<float> h(static_cast<std::size_t>(g) * static_cast<std::size_t>(g));
    const auto rows = iota_rows(g);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < g; ++x) {
            h[idx(x, z, g)] = hf.sample(-0.5f * hf.size() + static_cast<float>(x) * cell,
                                        -0.5f * hf.size() + static_cast<float>(z) * cell);
        }
    });
    std::vector<float> mean(h);
    const int radius = std::max(1, static_cast<int>(std::lround(kTrapRadiusM / cell)));
    box_blur(mean, g, radius);
    box_blur(mean, g, radius);
    const Noise noise(cfg.seed ^ 0x53414E44u);
    std::vector<float> sand(h.size());
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < g; ++x) {
            const std::size_t i = idx(x, z, g);
            const glm::vec3 p_km{(-0.5f * hf.size() + static_cast<float>(x) * cell) / 1000.0f,
                                 0.0f,
                                 (-0.5f * hf.size() + static_cast<float>(z) * cell) / 1000.0f};
            const float field = 0.5f + 0.5f * noise.fbm(p_km * kSandFieldFreqPerKm, 3);
            const float depth = std::max(0.0f, mean[i] - h[i]);
            sand[i] = std::min(kSandFillFrac * depth, kInitialSandMaxM)
                    * smoothstep(kSandAvailLo, kSandAvailHi, field)
                    * smoothstep(kTrapMinDepthM, kTrapFullDepthM, depth);
        }
    });
    return upsample_bilinear(sand, g, hf.resolution());
}

// Albedo del polvo por edad de exposición de cada punto (grid albedo_res²).
std::vector<float> dust_albedo(const std::vector<float>& exposure_ga, int res, int albedo_res) {
    std::vector<float> a(static_cast<std::size_t>(albedo_res) * static_cast<std::size_t>(albedo_res));
    const float k = static_cast<float>(res - 1) / static_cast<float>(albedo_res - 1);
    for (int z = 0; z < albedo_res; ++z) {
        for (int x = 0; x < albedo_res; ++x) {
            const int fx = static_cast<int>(std::lround(static_cast<float>(x) * k));
            const int fz = static_cast<int>(std::lround(static_cast<float>(z) * k));
            const float dust = 1.0f - std::exp(-exposure_ga[idx(fx, fz, res)] / kDustSettleGa);
            a[idx(x, z, albedo_res)] = std::lerp(kBasaltAlbedo, kDustAlbedo, dust);
        }
    }
    return a;
}

} // namespace

MacroPriors mars_priors(const PriorsContext& ctx) {
    // El cañón: priors del mundo «cañón» con la serie de la corteza marciana.
    MacroPriors p = canyon_priors(ctx);
    p.lem.strata.layers = mars_column(ctx.noise);
    p.lem.export_drainage = false;
    for (float& a : p.lem.inflow_m2) {
        a *= kOverflowScale;
    }
    // Misma cota objetivo que el generador (2 × la altura de montaña).
    const float uplift_total_m = 2.0f * ctx.cfg.mountain_height_m;
    LemStats stats;
    std::vector<float> relief = run_lem(p.uplift, p.lithology, p.res, ctx.macro_cell,
                                        uplift_total_m, kLemIterations, ctx.wind, p.seabed,
                                        &stats, /*closed_border=*/true, p.lem);
    superpose_craters(relief,
                      early_cratering(ctx, p.res, p.margin, mars_history(ctx.cfg).early),
                      p, uplift_total_m);
    p.relief = std::move(relief);
    p.relief_stats = std::move(stats);
    return p;
}

impacts::HistoryParams mars_history_params(const TerrainConfig& cfg) {
    impacts::HistoryParams p;
    // Dominio ampliado por el margen simulado: los cráteres de las franjas
    // del margen también cuentan para el relieve del LEM.
    p.domain_m = cfg.size_m * (1.0f + 2.0f * recipe_for(cfg.world).sim_margin);
    const float cell = cfg.size_m / static_cast<float>(std::max(cfg.resolution - 1, 1));
    p.min_diameter_m = kMinCraterCells * cell;
    p.max_diameter_m = kMaxDiameterM;
    p.surface_age_ga = kSurfaceAgeGa;
    p.production = {kN1PerKm2, kKneeM, kSlopeSmall, kSlopeLarge};
    p.diffusivity_m2_per_myr = kDiffusivityM2PerMyr;
    p.erase_ratio = kEraseRatio;
    p.seed = (static_cast<std::uint64_t>(cfg.seed) << 32) ^ 0x4D415253ull; // "MARS"
    return p;
}

MarsHistory mars_history(const TerrainConfig& cfg) {
    std::vector<Impact> all = impacts::sample_history(mars_history_params(cfg));
    const auto split = std::partition_point(all.begin(), all.end(), [](const Impact& i) {
        return i.age_ga > kMarsFluvialEndGa;
    });
    return {std::vector<Impact>(all.begin(), split), std::vector<Impact>(split, all.end())};
}

namespace {

// Pendiente máxima del terreno donde el cuenco se apoya entero en su brecha:
// sumada al reposo (tan 0,65) no llega a kBrecciaRockTan.
constexpr float kCraterGroundTan = 0.30f;

// Celdas dentro del cuenco de algún impacto (1). `before` es el relieve previo:
// un impacto en la pared del cañón no convierte su roca en derrubio.
std::vector<std::uint8_t> crater_breccia(const Heightfield& before,
                                         std::span<const Impact> impacts) {
    const int res = before.resolution();
    const float cell = before.cell_size();
    const float half = 0.5f * before.size();
    const auto to_cell = [&](float w) {
        return std::clamp(static_cast<int>(std::lround((w + half) / cell)), 0, res - 1);
    };
    std::vector<std::uint8_t> mask(before.data().size(), 0);
    for (const Impact& imp : impacts) {
        const float r = 0.5f * imp.diameter_m;
        for (int z = to_cell(imp.z_m - r); z <= to_cell(imp.z_m + r); ++z) {
            for (int x = to_cell(imp.x_m - r); x <= to_cell(imp.x_m + r); ++x) {
                const std::size_t i = idx(x, z, res);
                const float dx = before.world_x(x) - imp.x_m;
                const float dz = before.world_z(z) - imp.z_m;
                if (mask[i] != 0 || dx * dx + dz * dz > r * r) {
                    continue;
                }
                const glm::vec3 n = before.normal_at(x, z);
                mask[i] = std::hypot(n.x, n.z) <= kCraterGroundTan * n.y ? 1 : 0;
            }
        }
    }
    return mask;
}

} // namespace

std::vector<std::uint8_t> apply_mars_late_impacts(TerrainData& data, const TerrainConfig& cfg) {
    Heightfield& hf = data.height;
    const int res = hf.resolution();
    std::vector<float> exposure(hf.data().size(), kSurfaceAgeGa);
    impacts::Surface s{res, hf.cell_size(), -0.5f * hf.size(), hf.data(), exposure, {}};
    const std::vector<Impact> late = mars_history(cfg).late;
    std::vector<std::uint8_t> breccia = crater_breccia(hf, late);
    run_period(s, late, late_epoch_ages());
    data.albedo_res = std::min(res, kAlbedoMaxRes);
    data.surface_albedo = dust_albedo(exposure, res, data.albedo_res);
    return breccia;
}

RockfallParams mars_rockfall_params() noexcept {
    RockfallParams p;
    p.creep_dose_m2 = kDiffusivityM2PerMyr * kTalusAgeMyr;
    return p;
}

void deposit_mars_sand(TerrainData& data, const TerrainConfig& cfg) {
    Heightfield& hf = data.height;
    const std::vector<float> bed(hf.data());
    std::vector<float> sand = settle_sand_on_relief(cfg, bed, trapped_sand(data, cfg));
    for (std::size_t i = 0; i < sand.size(); ++i) {
        hf.data()[i] = bed[i] + sand[i];
    }
    // El polvo no se sostiene en las pendientes fuertes (queda el basalto) y
    // la arena basáltica es más oscura que el polvo.
    const int res = hf.resolution();
    const int ar = data.albedo_res;
    const float k = static_cast<float>(res - 1) / static_cast<float>(ar - 1);
    const auto rows = iota_rows(ar);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < ar; ++x) {
            const int fx = static_cast<int>(std::lround(static_cast<float>(x) * k));
            const int fz = static_cast<int>(std::lround(static_cast<float>(z) * k));
            const glm::vec3 n = hf.normal_at(fx, fz);
            const float tan_slope =
                std::sqrt(std::max(0.0f, 1.0f - n.y * n.y)) / std::max(n.y, 1e-3f);
            float& albedo = data.surface_albedo[idx(x, z, ar)];
            albedo = std::lerp(albedo, kBasaltAlbedo,
                               smoothstep(kDustShedTanLo, kDustShedTanHi, tan_slope));
            const float sandy = smoothstep(0.0f, kSandCoverM, sand[idx(fx, fz, res)]);
            albedo = std::lerp(albedo, kSandAlbedo, sandy);
        }
    });
    data.sand_m = std::move(sand);
}

MarsMetrics measure_mars(const TerrainData& data) {
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    const std::size_t n = hf.data().size();
    MarsMetrics m;
    const auto [lo, hi] = std::minmax_element(hf.data().begin(), hf.data().end());
    m.relief_m = *hi - *lo;
    double sum = 0.0;
    double sand_sum = 0.0;
    std::size_t sandy = 0;
    std::size_t walls = 0;
    const bool has_sand = data.sand_m.size() == n;
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t i = idx(x, z, res);
            sum += static_cast<double>(hf.data()[i]);
            const glm::vec3 nrm = hf.normal_at(x, z);
            if (std::sqrt(std::max(0.0f, 1.0f - nrm.y * nrm.y)) > nrm.y) {
                ++walls; // pendiente > 45°
            }
            if (has_sand && data.sand_m[i] >= kSandCoverM) {
                ++sandy;
                sand_sum += static_cast<double>(hf.data()[i]);
            }
        }
    }
    m.wall_frac = static_cast<float>(walls) / static_cast<float>(n);
    m.sand_area_frac = static_cast<float>(sandy) / static_cast<float>(n);
    m.world_mean_height_m = static_cast<float>(sum / static_cast<double>(n));
    m.sand_mean_height_m =
        sandy > 0 ? static_cast<float>(sand_sum / static_cast<double>(sandy)) : 0.0f;
    return m;
}

std::string mars_report(const TerrainData& data) {
    const MarsMetrics m = measure_mars(data);
    const MarsHistory h = mars_history(data.config);
    char buf[512];
    std::snprintf(buf, sizeof(buf),
                  "marte: desnivel %.0f m; pared (>45 deg) %.1f %% del area; arena %.1f %% del "
                  "area a cota media %.0f m (mundo %.0f m)\n"
                  "marte: %zu impactos anteriores al canon y %zu posteriores\n",
                  static_cast<double>(m.relief_m), 100.0 * static_cast<double>(m.wall_frac),
                  100.0 * static_cast<double>(m.sand_area_frac),
                  static_cast<double>(m.sand_mean_height_m),
                  static_cast<double>(m.world_mean_height_m), h.early.size(), h.late.size());
    return buf;
}

} // namespace terrain
