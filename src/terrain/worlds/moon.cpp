// Mundo «luna»: superficie lunar esculpida por impactos, sin agua ni aire.
//
// El relieve sale de simular el bombardeo en orden cronológico sobre una
// corteza inicialmente plana:
//  - Los impactos siguen la función de producción lunar (ley de potencias por
//    tramos) y la cronología de Neukum, con el flujo concentrado en el
//    bombardeo temprano. Los grandes lejanos (decenas de km) cuyo borde o
//    eyecta alcanzan el recorte dan el relieve regional: cuencas y tierras
//    altas que nadie dibuja.
//  - Cada impacto excava sobre el plano regional del terreno previo,
//    oblitera lo que había dentro y deposita borde y eyecta (impacts.h).
//  - Entre impactos, la difusión topográfica (jardinería de los impactos por
//    debajo de la resolución) redondea bordes y rellena cuencos: la edad se
//    lee en la forma. Se aplica por épocas, implícita, no por impacto.
//  - Si el seed lo da, una inundación de lava rellena las depresiones hasta
//    una cota y borra los cráteres anteriores: un mar basáltico liso y oscuro
//    que solo conserva los cráteres posteriores.
//  - El albedo sale de la composición del material en superficie (tierras
//    altas claras, basalto oscuro, eyecta que se mezcla) y de su madurez por
//    la edad de exposición (eyecta joven más clara).

#include "terrain/worlds/moon.h"

#include "terrain/macro_priors.h"

#include <algorithm>
#include <cmath>
#include <execution>
#include <functional>

namespace terrain {

namespace {

using impacts::Impact;

// Edad de la corteza más antigua del recorte (tierras altas, Ga).
constexpr float kSurfaceAgeGa = 4.1f;
// Producción: N(>1 km) de toda la historia por km² (tierras altas saturadas
// a escala kilométrica), pendiente acumulada -3 bajo 1 km y -2 por encima
// (Neukum et al. 2001; Hartmann 1999).
constexpr double kN1PerKm2 = 0.25;
constexpr double kKneeM = 1000.0;
constexpr double kSlopeSmall = 3.0;
constexpr double kSlopeLarge = 2.0;
// El menor cráter que la malla resuelve (cuenco de dos celdas: ~5 m, el que
// todavía marca el mapa de normales del render) y el mayor
// que se considera: el recorte está en una región sin cuencas de más de
// 20 km a su alcance (sus paredes de 2-3 km lo convertirían en otro paisaje,
// el de una pared de cuenca); los mayores que caben dan el relieve regional.
constexpr float kMinCraterCells = 2.0f;
constexpr float kMaxDiameterM = 20000.0f;
// Difusividad topográfica actual de los impactos por debajo de la resolución
// (m²/Myr). Fassett y Thomson (2014) miden ~5.5 para cráteres de 0.1-1 km con
// TODA la jardinería incluida; aquí los impactos de más de unos metros ya se
// simulan y solo queda la fracción fina. El ritmo sigue al flujo de impactos
// (impacts::degradation_dose_m2).
constexpr float kDiffusivityM2PerMyr = 0.06f;
constexpr float kEraseRatio = 0.6f;
// Épocas: de igual dosis de difusión (el bombardeo temprano concentra el
// flujo) más una serie geométrica hacia el presente para que los cráteres
// jóvenes no reciban la difusión de toda una época larga.
constexpr int kDoseEpochs = 24;
constexpr double kYoungEpochStartGa = 3.0;
constexpr double kYoungEpochEndGa = 0.005;
constexpr double kYoungEpochRatio = 0.6;
// Mar: probabilidad por seed, rango de edades del vulcanismo de mar
// (3.1-3.9 Ga en las muestras del Apolo) y del cuantil de relleno.
constexpr float kMareChance = 0.6f;
constexpr float kMareAgeMinGa = 3.3f;
constexpr float kMareAgeMaxGa = 3.8f;
constexpr float kMareLevelMin = 0.30f;
constexpr float kMareLevelMax = 0.60f;
// Albedo normal maduro de tierras altas (anortosita) y de mar (basalto), y
// aclarado del material recién expuesto, que se oscurece con la edad por
// meteorización espacial (rayos de cráteres copernicanos, < 1 Ga).
constexpr float kHighlandAlbedo = 0.16f;
constexpr float kMareAlbedo = 0.075f;
constexpr float kFreshGain = 0.6f;
constexpr float kMaturityGa = 0.3f;
// Teselas para aplicar en paralelo los cráteres pequeños: cuatro colores de
// teselas no vecinas; un cráter cuya ventana sea menor que media tesela no
// alcanza otra tesela del mismo color.
constexpr int kTileCells = 128;
constexpr float kParallelReachCells = 48.0f;
// Holgura del punto más bajo sobre el nivel del mar de la config (en los
// mundos sin océano el mar queda por debajo de todo).
constexpr float kDatumClearanceM = 20.0f;
// Paso del submuestreo con que se mide el cuantil de la lava.
constexpr size_t kQuantileStride = 7;
constexpr int kLithoRes = 64;

float hash01(std::uint32_t seed, std::uint32_t k) {
    std::uint32_t h = seed * 0x9E3779B1u ^ (k + 0x7F4A7C15u) * 0x85EBCA6Bu;
    h ^= h >> 16u;
    h *= 0x7FEB352Du;
    h ^= h >> 15u;
    h *= 0x846CA68Bu;
    h ^= h >> 16u;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

// Aplica un lote de impactos contemporáneos (misma época). Los grandes, en
// orden cronológico con las filas en paralelo; los pequeños, por teselas de
// cuatro colores: dentro de un color ninguna ventana se solapa, así que el
// resultado no depende del número de hilos.
void apply_batch(impacts::Surface& s, std::span<const Impact> batch) {
    const float small_reach = 0.5f * static_cast<float>(kTileCells) - 1.0f;
    const int tiles = (s.res + kTileCells - 1) / kTileCells;
    std::vector<std::vector<const Impact*>> by_tile(static_cast<size_t>(tiles * tiles));
    const auto tile_of = [&](float w) {
        const float cell = std::clamp((w - s.origin_m) / s.cell_m, 0.0f,
                                      static_cast<float>(s.res - 1));
        return static_cast<int>(cell) / kTileCells;
    };
    for (const Impact& imp : batch) {
        const float reach = impacts::impact_reach_cells(imp, s.cell_m);
        if (reach >= small_reach) {
            impacts::apply_impact(s, imp, reach >= kParallelReachCells);
            continue;
        }
        by_tile[static_cast<size_t>(tile_of(imp.z_m) * tiles + tile_of(imp.x_m))]
            .push_back(&imp);
    }
    for (int color = 0; color < 4; ++color) {
        std::vector<int> group;
        for (int tz = color >> 1; tz < tiles; tz += 2) {
            for (int tx = color & 1; tx < tiles; tx += 2) {
                group.push_back(tz * tiles + tx);
            }
        }
        std::for_each(std::execution::par, group.begin(), group.end(), [&](int t) {
            for (const Impact* imp : by_tile[static_cast<size_t>(t)]) {
                impacts::apply_impact(s, *imp, false);
            }
        });
    }
}

// Cota del cuantil q del relieve actual (submuestreo fijo: determinista).
float height_quantile(std::span<const float> h, float q) {
    std::vector<float> sample;
    sample.reserve(h.size() / kQuantileStride + 1);
    for (size_t i = 0; i < h.size(); i += kQuantileStride) {
        sample.push_back(h[i]);
    }
    const size_t k = std::min(sample.size() - 1,
                              static_cast<size_t>(q * static_cast<float>(sample.size())));
    std::nth_element(sample.begin(), sample.begin() + static_cast<std::ptrdiff_t>(k),
                     sample.end());
    return sample[k];
}

// Edades frontera de las épocas, de la más vieja (la corteza) a hoy.
std::vector<double> epoch_boundaries() {
    std::vector<double> ages;
    const double n_total = impacts::neukum_n1(kSurfaceAgeGa);
    for (int e = 0; e < kDoseEpochs; ++e) {
        const double n = n_total * (1.0 - static_cast<double>(e) / kDoseEpochs);
        ages.push_back(impacts::neukum_age(n, kSurfaceAgeGa));
    }
    for (double a = kYoungEpochStartGa; a > kYoungEpochEndGa; a *= kYoungEpochRatio) {
        ages.push_back(a);
    }
    ages.push_back(0.0);
    std::sort(ages.begin(), ages.end(), std::greater<>());
    ages.erase(std::unique(ages.begin(), ages.end()), ages.end());
    return ages;
}

// Historia completa, época a época: los impactos de su intervalo (la lava se
// emplaza en su instante dentro de la época) y después la difusión de la
// dosis de la época.
void run_history(impacts::Surface& s, const std::vector<Impact>& history,
                 const MareEvent& mare) {
    const std::vector<double> ages = epoch_boundaries();
    size_t next = 0;
    bool flooded = !mare.happens;
    const auto take_until = [&](double age) {
        const size_t first = next;
        while (next < history.size() && history[next].age_ga > age) {
            ++next;
        }
        apply_batch(s, std::span(history).subspan(first, next - first));
    };
    for (size_t e = 1; e < ages.size(); ++e) {
        const double end_age = e + 1 == ages.size() ? -1.0 : ages[e];
        if (!flooded && mare.age_ga > end_age) {
            take_until(mare.age_ga);
            const float level = height_quantile(s.height, mare.level_quantile);
            impacts::flood_lava(s, level, mare.age_ga);
            flooded = true;
        }
        take_until(end_age);
        const double dose = impacts::degradation_dose_m2(ages[e - 1], kDiffusivityM2PerMyr)
                          - impacts::degradation_dose_m2(ages[e], kDiffusivityM2PerMyr);
        impacts::diffuse(s.height, s.res, s.cell_m, static_cast<float>(dose));
    }
}

// Albedo normal por composición y madurez del material en superficie.
std::vector<float> regolith_albedo(std::span<const float> exposure_age,
                                   std::span<const float> composition) {
    std::vector<float> albedo(exposure_age.size());
    for (size_t i = 0; i < albedo.size(); ++i) {
        const float base = std::lerp(kHighlandAlbedo, kMareAlbedo,
                                     std::clamp(composition[i], 0.0f, 1.0f));
        const float fresh = std::exp(-std::max(exposure_age[i], 0.0f) / kMaturityGa);
        albedo[i] = base * (1.0f + kFreshGain * fresh);
    }
    return albedo;
}

} // namespace

// El relieve lunar no pasa por el LEM (ReliefEngine::Impacts): estos priors
// solo existen para el dispatch genérico de make_priors.
MacroPriors moon_priors(const PriorsContext& ctx) {
    return priors::inland(ctx);
}

impacts::HistoryParams moon_history_params(const TerrainConfig& cfg) {
    impacts::HistoryParams p;
    p.domain_m = cfg.size_m;
    const float cell = cfg.size_m / static_cast<float>(std::max(cfg.resolution - 1, 1));
    p.min_diameter_m = kMinCraterCells * cell;
    p.max_diameter_m = kMaxDiameterM;
    p.surface_age_ga = kSurfaceAgeGa;
    p.production = {kN1PerKm2, kKneeM, kSlopeSmall, kSlopeLarge};
    p.diffusivity_m2_per_myr = kDiffusivityM2PerMyr;
    p.erase_ratio = kEraseRatio;
    p.seed = (static_cast<std::uint64_t>(cfg.seed) << 32) ^ 0x4C554E41ull; // "LUNA"
    return p;
}

MareEvent moon_mare_event(const TerrainConfig& cfg) {
    MareEvent m;
    m.happens = hash01(cfg.seed, 1) < kMareChance;
    m.age_ga = std::lerp(kMareAgeMinGa, kMareAgeMaxGa, hash01(cfg.seed, 2));
    m.level_quantile = std::lerp(kMareLevelMin, kMareLevelMax, hash01(cfg.seed, 3));
    return m;
}

void build_moon_relief(TerrainData& data, const TerrainConfig& cfg) {
    Heightfield& hf = data.height;
    const int res = hf.resolution();
    const size_t cells = static_cast<size_t>(res) * static_cast<size_t>(res);
    std::fill(hf.data().begin(), hf.data().end(), 0.0f);
    std::vector<float> exposure(cells, kSurfaceAgeGa);
    std::vector<float> composition(cells, 0.0f);
    impacts::Surface s{res, hf.cell_size(), -0.5f * hf.size(), hf.data(), exposure,
                       composition};

    run_history(s, impacts::sample_history(moon_history_params(cfg)),
                moon_mare_event(cfg));

    // Altitudes reales sobre el nivel de base del recorte, y siempre por
    // encima del mar de la config (que en un mundo sin océano no existe).
    const float lowest = *std::min_element(hf.data().begin(), hf.data().end());
    const float datum = std::max(cfg.base_altitude_m,
                                 cfg.sea_level + kDatumClearanceM - lowest);
    for (float& h : hf.data()) {
        h += datum;
    }

    data.surface_albedo = regolith_albedo(exposure, composition);
    data.albedo_res = res;
    // Campos que el resto del pipeline espera: litología neutra (la térmica
    // usa la resistencia de la formación media), clima neutro y sin costa.
    data.litho_res = kLithoRes;
    data.lithology.assign(static_cast<size_t>(kLithoRes) * kLithoRes, 0.5f);
    data.coast_cliff.assign(data.lithology.size(), 0.0f);
    data.climate.assign(cells, 0.5f);
}

} // namespace terrain
