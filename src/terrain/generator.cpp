#include "terrain/generator.h"

#include "terrain/barren.h"
#include "terrain/biome_field.h"
#include "terrain/coast.h"
#include "terrain/crop_window.h"
#include "terrain/ecology.h"
#include "terrain/erosion.h"
#include "terrain/foredune.h"
#include "terrain/lem.h"
#include "terrain/macro_priors.h"
#include "terrain/noise.h"
#include "terrain/stand.h"
#include "terrain/world_recipe.h"
#include "terrain/worlds/mars.h"
#include "terrain/worlds/moon.h"
#include "terrain/worlds/dunes.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <execution>
#include <limits>
#include <numeric>
#include <vector>

namespace terrain {

namespace {

// Frecuencias en 1/km: el ruido se muestrea con la posición en kilómetros
// para que los parámetros sean independientes del tamaño del mapa.
constexpr float kWarpFreq = 0.35f;

// Reparto roca/hierba dentro de la fracción de afloramiento física: ruido
// isótropo de ~25 m de longitud de onda, nunca por debajo de 4 celdas (en
// mallas gruesas un ruido más fino que la celda vuelve a dar peine).
// perlin: |n| ≲ 0.7 → umbral 0.5 ± 0.4.
constexpr float kRockDitherWaveM = 50.0f;
constexpr float kRockDitherMinCells = 8.0f;
constexpr float kRockDitherAmp = 0.6f;
// Margen (m) a cada lado del eje del río alóctono en el que su corriente se
// lleva el derrubio de las laderas (keep_trunk_clear).
constexpr float kTrunkBankM = 30.0f;

float smoothstep(float edge0, float edge1, float x) {
    const float t = glm::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

std::vector<int> row_indices(int res) {
    std::vector<int> rows(static_cast<size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    return rows;
}

struct CoastSample {
    float continent;
    float climate;
};

// Prior de continentalidad + clima en un punto (compartido entre el uplift
// macro y la amplificación). N2: esto ya NO dibuja la costa — es el prior
// débil de uplift (dónde puede haber tierra, con bahías/penínsulas por warp
// compuesto). La línea de costa emerge después como contorno h=0 del relieve
// que el LEM erosiona sobre fondo marino real. Los islotes satélite
// estampados en anillo se eliminaron: emergen del propio prior (skerries).
CoastSample coast_at(const Noise& noise, const TerrainConfig& cfg,
                     const glm::vec3& p_km) {
    const float half_km = cfg.size_m * 0.5f / 1000.0f;
    const glm::vec3 pw = noise.warp(
        noise.warp(p_km, 1.8f, 0.12f), cfg.coast_warp_m / 1000.0f, kWarpFreq);

    // Lóbulos macro (λ ~11 km): penínsulas y bahías de escala kilométrica.
    // El warp fino ya dibuja calas; sin esto la isla era un disco con flecos.
    const float lobe =
        noise.fbm(pw * 0.09f + glm::vec3{5.9f, 0.0f, -31.7f}, 2);
    const float d = glm::length(glm::vec2{pw.x, pw.z}) / half_km
                  + 0.22f * lobe;
    // El prior muere ANTES del antiguo radio de disco (0.92): la tierra
    // emergente se queda donde el uplift aún sostiene relieve sobre la
    // transgresión, no en la isohipsa de una función de distancia.
    float continent = 1.0f - smoothstep(cfg.island_radius, 0.92f, d);

    const float climate_raw =
        noise.fbm(pw * 0.14f + glm::vec3{-64.2f, 0.0f, 38.5f}, 2) * 0.5f + 0.5f;
    const float climate = smoothstep(0.42f, 0.58f, climate_raw);

    // El mar SIEMPRE rodea el mapa. Distancia CHEBYSHEV al borde del dominio
    // (no radial): el fade sigue el cuadrado real del mapa y las esquinas no
    // recortan la tierra en arco de círculo.
    const float d_edge =
        std::max(std::abs(p_km.x), std::abs(p_km.z)) / half_km;
    continent *= 1.0f - smoothstep(0.86f, 0.98f, d_edge);

    // N2 rank 2: el "tramo acantilado" ya no es un sector de ruido (fbm
    // cliff_raw) ni un proxy de lóbulo (headland) — se calcula aparte como
    // EXPOSICIÓN al oleaje (fetch con la rosa de vientos sobre el prior) ×
    // RESISTENCIA litológica, en compute_coast_cliff().
    return {continent, climate};
}

// Acantilado por exposición + resistencia (N2 rank 2). Fetch barato sobre la
// máscara de continentalidad ANTES del perfil de costa: para cada celda de la
// franja litoral del prior se mide cuánto mar abierto ve con la misma rosa de
// vientos del oleaje (compass "de dónde sopla", pesos (1-f)+3f·align² — la
// convención de coast.cpp); la exposición se cruza con la dureza de la
// formación litológica local (la misma que el LEM consume). Costa expuesta y
// dura → el uplift aguanta hasta el agua y el acantilado EMERGE del corte
// relieve×mar; costa abrigada o blanda → perfil bajo, playas y marismas.
std::vector<float> compute_coast_cliff(const std::vector<float>& continent,
                                       const std::vector<float>& lithology,
                                       int macro_res, float macro_cell,
                                       const TerrainConfig& cfg) {
    constexpr int kRayCount = 16;
    constexpr float kSeaPrior = 0.10f;  // por debajo, el prior es mar
    constexpr float kFetchCapM = 3000.0f;
    const int cap_cells = std::max(2, static_cast<int>(kFetchCapM / macro_cell));

    float weights[kRayCount];
    {
        const float wind_rad = cfg.wind_dir_deg * 3.14159265f / 180.0f;
        const float wind_x = std::sin(wind_rad);
        const float wind_z = -std::cos(wind_rad);
        float sum = 0.0f;
        for (int k = 0; k < kRayCount; ++k) {
            const float ang =
                static_cast<float>(k) * 2.0f * 3.14159265f / kRayCount;
            const float align = std::max(
                0.0f, std::cos(ang) * wind_x + std::sin(ang) * wind_z);
            weights[k] =
                (1.0f - cfg.wind_focus) + cfg.wind_focus * 3.0f * align * align;
            sum += weights[k];
        }
        for (float& w : weights) {
            w /= sum;
        }
    }

    std::vector<float> cliff(continent.size(), 0.0f);
    const auto rows = row_indices(macro_res);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < macro_res; ++x) {
            const size_t i = static_cast<size_t>(z) * macro_res + x;
            // Solo la franja litoral del prior: tierra adentro el exponente
            // del uplift apenas nota el cliff (continent ~1).
            if (continent[i] < kSeaPrior || continent[i] > 0.85f) {
                continue;
            }
            float exposure = 0.0f;
            for (int k = 0; k < kRayCount; ++k) {
                const float ang =
                    static_cast<float>(k) * 2.0f * 3.14159265f / kRayCount;
                const float dx = std::cos(ang);
                const float dz = std::sin(ang);
                float fetch = 0.0f;
                for (int t = 1; t <= cap_cells; ++t) {
                    const int sx = x + static_cast<int>(std::lround(dx * t));
                    const int sz = z + static_cast<int>(std::lround(dz * t));
                    if (sx < 0 || sz < 0 || sx >= macro_res || sz >= macro_res) {
                        fetch = static_cast<float>(cap_cells); // mar abierto
                        break;
                    }
                    if (continent[static_cast<size_t>(sz) * macro_res + sx]
                        >= kSeaPrior) {
                        break; // el rayo tocó tierra del prior
                    }
                    fetch = static_cast<float>(t);
                }
                exposure += weights[k] * fetch / static_cast<float>(cap_cells);
            }
            const float hardness = 1.0f - lithology[i];
            cliff[i] = smoothstep(0.12f, 0.45f, exposure)
                     * (0.25f + 0.75f * hardness);
        }
    });
    return cliff;
}

// Relieve tectónico relativo en p_km (sin normalizar): cresta ridged sobre
// un dominio con warp (eje sinuoso) y comprimido a través del eje (λ ~12 km
// a lo largo, ~5 km a través), con perfil transversal ridged^γ (γ = 0.7:
// flancos anchos que mantienen uplift hasta media ladera; con γ = 1.5 la
// cordillera era un filo estrecho y la cumbre no pasaba de ~840 m), por la
// amplitud de las culminaciones a lo largo del eje y por la masa regional
// que decide dónde vive la cordillera.
constexpr float kCrestGamma = 0.7f;
// Amplitud (km) del warp del eje: con 1.4 la divisoria era casi recta a escala
// de isla; 1.9 la hace serpentear entre macizos.
constexpr float kCrestWarpKm = 1.9f;
// Uplift mínimo a lo largo del eje entre culminaciones: con 0.30 el collado
// entre los dos macizos bajaba a una silla verde y llana y la cordillera se
// leía como dos pirámides sueltas; con 0.50 la divisoria es continua y las
// cumbres siguen teniendo alturas distintas.
constexpr float kCulminationFloor = 0.50f;
// Litología: peso y frecuencia (1/km) de la fracturación isótropa frente a
// las bandas de rumbo.
constexpr float kFractureShare = 0.40f;
constexpr float kFractureFreqPerKm = 1.4f;
// Percentil del relieve que satura a u = 1 (el 15 % más alto del campo):
// núcleos de cordillera con uplift pleno pero sin bloque uniforme (con el
// espinazo saturado ancho el LEM dejaba una MESA con peine de barrancos).
constexpr float kReliefPercentile = 0.85f;
// Uplift mínimo fuera de la cordillera (fracción del pleno): colinas bajas.
constexpr float kUpliftFloor = 0.20f;

// Estribaciones transversales (iter. 10): en los flancos el uplift se modula
// con crestas ridged alargadas A TRAVÉS del eje (λ ~3.3 km a lo largo, ~8 km a
// través), de espaciado y longitud desiguales. Con el flanco de uplift
// uniforme el drenaje bajaba en un peine de 12-15 barrancos paralelos,
// equiespaciados y de igual hondura; con las estribaciones el agua converge
// en las vaguadas entre ellas: valles mayores con afluentes que bajan
// oblicuos por los costados de cada espolón. La divisoria no se toca (peso 0
// en la cresta) y el LEM sigue tallando todas las formas.
constexpr float kSpurDepth = 0.70f;
constexpr float kSpurFreqAlong = 0.30f;  // 1/km a lo largo del eje
constexpr float kSpurFreqAcross = 0.12f; // 1/km a través del eje

float spur_factor(const Noise& noise, float u, float v, float crest_profile) {
    const float spur = smoothstep(
        0.35f, 0.95f,
        noise.ridged(glm::vec3{u * kSpurFreqAlong, 0.0f, v * kSpurFreqAcross}
                         + glm::vec3{-12.9f, 0.0f, 33.1f},
                     2));
    const float flank = 1.0f - smoothstep(0.72f, 0.97f, crest_profile);
    return 1.0f - kSpurDepth * flank * (1.0f - spur);
}

float tectonic_relief(const Noise& noise, glm::vec2 axis, glm::vec3 p_km) {
    const glm::vec3 pw = noise.warp(p_km, kCrestWarpKm, 0.12f);
    const float u = pw.x * axis.x + pw.z * axis.y;
    const float v = -pw.x * axis.y + pw.z * axis.x;
    const float crest = noise.ridged(
        glm::vec3{u * 0.08f, 0.0f, v * 0.20f} + glm::vec3{19.3f, 0.0f, -7.4f}, 4);
    const float crest_profile = std::pow(crest, kCrestGamma);
    const float culmination = smoothstep(
        -0.55f, 0.55f,
        noise.fbm(glm::vec3{u * 0.30f, 0.0f, v * 0.08f} + glm::vec3{-3.3f, 0.0f, 71.2f}, 2));
    const float mass = smoothstep(
        0.25f, 0.75f,
        noise.fbm(p_km * 0.10f + glm::vec3{53.7f, 0.0f, -11.9f}, 2) * 0.5f + 0.5f);
    return crest_profile * spur_factor(noise, u, v, crest_profile)
         * (kCulminationFloor + (1.0f - kCulminationFloor) * culmination)
         * (0.35f + 0.65f * mass);
}

// Divide el campo por su percentil `q` y satura a 1: solo las culminaciones
// más altas llegan a u = 1 (el contrato de cota de cumbre se calibra ahí).
void normalize_to_percentile(std::vector<float>& field, float q) {
    if (field.empty()) {
        return;
    }
    std::vector<float> sorted(field);
    const size_t k = std::min(sorted.size() - 1,
                              static_cast<size_t>(q * static_cast<float>(sorted.size())));
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(k), sorted.end());
    const float top = std::max(sorted[k], 1e-6f);
    for (float& f : field) {
        f = std::min(1.0f, f / top);
    }
}

// Litología en p_km (0 = roca dura … 1 = blanda), con (u, v) las coordenadas
// a lo largo y a través del rumbo tectónico.
float lithology_at(const Noise& noise, glm::vec2 axis, const glm::vec3& p_km) {
    const float u = p_km.x * axis.x + p_km.z * axis.y;
    const float v = -p_km.x * axis.y + p_km.z * axis.x;
    // Litología por formaciones (feedback 2026-07-10 "U de
    // cabeceras"): bandas de roca siguiendo el rumbo
    // tectónico (estratos ~paralelos al orógeno, λ ~5 km a lo
    // largo / ~1.8 km a través) con contactos suaves. 0 = dura,
    // 1 = blanda; el LEM disecciona cada formación a SU escala —
    // se acabó la longitud de onda única de barrancos.
    const float banded = noise.fbm(glm::vec3{u * 0.20f, 0.0f, v * 0.55f}
                                       + glm::vec3{-31.6f, 0.0f, 44.9f},
                                   2);
    // Fracturación isótropa (~0.7 km): diaclasas y fallas menores
    // que no siguen el rumbo. Con solo las bandas, a lo largo de
    // un flanco la erodibilidad era uniforme y el LEM tallaba
    // barrancos paralelos equiespaciados; con zonas más blandas
    // repartidas, unos cauces ganan a sus vecinos, los capturan y
    // la red se ramifica con espaciado irregular.
    const float fractured =
        noise.fbm(p_km * kFractureFreqPerKm + glm::vec3{8.1f, 0.0f, -27.3f}, 2);
    const float geo = (1.0f - kFractureShare) * banded
                    + kFractureShare * fractured;
    const float geo01 = geo * 0.5f + 0.5f;
    // Contactos CONTINUOS: las bandas cuantizadas (floor ×4)
    // saltaban K ×1.7 y A₀ ×2.5 de golpe en cada contacto y el LEM
    // las tallaba como paredes rectas paralelas al rumbo, visibles
    // en el sombreado como bloques rectangulares.
    return smoothstep(0.15f, 0.85f, geo01);
}

// Isla oceánica: prior de continentalidad, acantilados por exposición,
// uplift tectónico con tierras bajas y skerries, y batimetría prior.
MacroPriors island_priors(const Noise& noise, const TerrainConfig& cfg,
                          int macro_res, float macro_cell, glm::vec2 axis) {
    std::vector<float> uplift(static_cast<size_t>(macro_res) * macro_res);
    std::vector<float> lithology(uplift.size());
    std::vector<float> seabed(uplift.size());
    const auto mrows = row_indices(macro_res);

    // Pasada 1: prior de continentalidad + litología. El fetch de
    // acantilados (pasada 2) necesita la MÁSCARA completa antes de que
    // el uplift decida nada — es el orden que rompe la circularidad
    // costa↔oleaje señalada en el dossier (rank 2).
    std::vector<float> continent_m(uplift.size());
    std::for_each(std::execution::par, mrows.begin(), mrows.end(), [&](int z) {
        for (int x = 0; x < macro_res; ++x) {
            const float wx = -cfg.size_m * 0.5f + static_cast<float>(x) * macro_cell;
            const float wz = -cfg.size_m * 0.5f + static_cast<float>(z) * macro_cell;
            const glm::vec3 p_km{wx / 1000.0f, 0.0f, wz / 1000.0f};
            continent_m[static_cast<size_t>(z) * macro_res + x] =
                coast_at(noise, cfg, p_km).continent;

            lithology[static_cast<size_t>(z) * macro_res + x] =
                lithology_at(noise, axis, p_km);
        }
    });

    // Pasada 2: acantilados por exposición al oleaje × resistencia.
    std::vector<float> cliff_m = compute_coast_cliff(
        continent_m, lithology, macro_res, macro_cell, cfg);

    // Pasada 3a: relieve tectónico relativo (dónde y cuánto levanta la
    // corteza), normalizado a su percentil alto. Antes el espinazo se
    // saturaba ancho a u = 1 (smoothstep + clamp): un bloque de uplift
    // uniforme que el LEM en equilibrio convierte en MESA con barrancos
    // paralelos en peine y cumbres a la misma cota. Ahora el campo es
    // continuo: el eje de la cordillera serpentea (warp de λ ~8 km), el
    // perfil transversal se estrecha hacia la divisoria (ridged^γ) y la
    // amplitud cambia a lo largo del eje (culminaciones) — picos de
    // alturas distintas, collados entre ellos y flancos que pierden
    // uplift hacia la costa, como en una cordillera real.
    std::vector<float> relief(uplift.size());
    std::for_each(std::execution::par, mrows.begin(), mrows.end(), [&](int z) {
        for (int x = 0; x < macro_res; ++x) {
            const float wx = -cfg.size_m * 0.5f + static_cast<float>(x) * macro_cell;
            const float wz = -cfg.size_m * 0.5f + static_cast<float>(z) * macro_cell;
            const glm::vec3 p_km{wx / 1000.0f, 0.0f, wz / 1000.0f};
            relief[static_cast<size_t>(z) * macro_res + x] =
                tectonic_relief(noise, axis, p_km);
        }
    });
    normalize_to_percentile(relief, kReliefPercentile);

    // Pasada 3b: uplift (relieve tectónico/tierras bajas), skerries y
    // batimetría prior.
    std::for_each(std::execution::par, mrows.begin(), mrows.end(), [&](int z) {
        for (int x = 0; x < macro_res; ++x) {
            const float wx = -cfg.size_m * 0.5f + static_cast<float>(x) * macro_cell;
            const float wz = -cfg.size_m * 0.5f + static_cast<float>(z) * macro_cell;
            const glm::vec3 p_km{wx / 1000.0f, 0.0f, wz / 1000.0f};
            const size_t mi = static_cast<size_t>(z) * macro_res + x;
            const float continent = continent_m[mi];

            // Tierras bajas: sectores enteros casi sin uplift (λ ~11 km)
            // → el LEM deja llanuras y colinas de pradera en vez de
            // flanco de montaña por toda la isla. La divisoria se
            // respeta: la cordillera no pierde su núcleo, pierde sus faldas.
            const float lowland = smoothstep(
                0.52f, 0.70f,
                noise.fbm(p_km * 0.09f + glm::vec3{-88.4f, 0.0f, 27.6f}, 2)
                        * 0.5f + 0.5f)
                * (1.0f - 0.70f * relief[mi]);
            // En sectores de costa expuesta el uplift NO se hunde hacia
            // el mar (exponente 1.5 → 0.4): la montaña llega a la costa
            // por sí misma y el acantilado es su cara contra el agua —
            // nada de mesetas artificiales pegadas después.
            float cell_uplift =
                std::pow(continent, 1.5f - 1.1f * cliff_m[mi])
                * (kUpliftFloor + (1.0f - kUpliftFloor) * relief[mi])
                * (1.0f - 0.92f * lowland);

            // Islotes skerries (N2): lóbulos SECUNDARIOS de uplift mar
            // adentro, en cadenas alineadas con el eje tectónico (los
            // archipiélagos reales siguen la estructura del orógeno). No
            // se estampa su silueta: son picos del mismo campo de uplift
            // que el LEM erosiona en cuanto asoman — la mayoría se queda
            // en roca que apenas rompe el agua, alguno llega a islote.
            const float half_km = cfg.size_m * 0.5f / 1000.0f;
            const float d_edge =
                std::max(std::abs(p_km.x), std::abs(p_km.z)) / half_km;
            const float sk_gate =
                smoothstep(0.22f, 0.05f, continent)
                * (1.0f - smoothstep(0.78f, 0.90f, d_edge));
            if (sk_gate > 0.01f) {
                // Umbral alto del ridged = dispersión: solo las crestas
                // más marcadas del campo tectónico asoman; el resto del
                // mar queda vacío (o en bajío sumergido). El warp curva
                // las cadenas — sin él salían segmentos rectos con
                // esquinas que delataban la rejilla tectónica.
                const glm::vec3 psk = noise.warp(p_km, 0.9f, 0.25f);
                const float su = psk.x * axis.x + psk.z * axis.y;
                const float sv = -psk.x * axis.y + psk.z * axis.x;
                const float chain = smoothstep(
                    0.68f, 0.90f,
                    noise.ridged(glm::vec3{su * 0.10f, 0.0f, sv * 0.45f}
                                     + glm::vec3{-57.2f, 0.0f, 21.8f},
                                 2));
                cell_uplift =
                    std::max(cell_uplift, 0.38f * sk_gate * chain);
            }
            uplift[mi] = cell_uplift;

            // Batimetría prior (N2): plataforma que cae a sea_depth donde
            // el prior de tierra muere. El LEM parte de aquí bajo el agua
            // (tectónica + difusión la retocan) — sustituye a la antigua
            // caída analítica h -= drop·sea_depth de la Fase B.
            seabed[mi] =
                -cfg.sea_depth
                * smoothstep(0.0f, 0.65f, 1.0f - continent);
        }
    });
    return {macro_res, 0, std::move(uplift), std::move(lithology),
            std::move(seabed), std::move(cliff_m)};
}

// Uplift mínimo de un recorte de tierra firme (fracción del pleno): entre
// las crestas quedan valles y collados altos, no llanura. La pendiente de
// equilibrio del LEM va con u^1.3: con 0.30 todo el recorte quedaba cerca de
// la pendiente de cabecera (46 % de la tierra a más de 45°).
constexpr float kInlandUpliftFloor = 0.12f;
// Frente de montaña: el uplift muere a los dos lados del eje tectónico, a
// esta fracción de la semianchura del dominio simulado medida A TRAVÉS del
// eje (la rampa empieza en kInlandFrontStart). Más allá queda el antepaís a
// cota de nivel de base. El dominio visible llega como mucho a 2/3 de esa
// semianchura (margen 0.25): queda entero dentro de la cordillera.
// Percentil del relieve tectónico que satura a u = 1 en un recorte: solo las
// culminaciones. Con el 0.85 de la isla (donde el prior de continentalidad y
// las tierras bajas ya rebajan casi todo el campo) el 15 % del recorte
// quedaba a uplift pleno y el 38 % de la tierra pasaba de 45°.
constexpr float kInlandReliefPercentile = 0.97f;
constexpr float kInlandFrontStart = 0.72f;
constexpr float kInlandFrontEnd = 0.82f;

// Recorte de tierra firme (sin océano): el LEM corre sobre el dominio visible
// más un margen por borde y el nivel de base queda FUERA: en los dos
// antepaíses paralelos al eje tectónico. A lo largo del eje el borde simulado
// es cerrado (sin flujo), así que la cordillera atraviesa el recorte con su
// divisoria y sus valles transversales en vez de caer por los cuatro lados
// como un macizo aislado, y los ríos salen del dominio con la pendiente que
// les da la red completa.
MacroPriors inland_priors(const Noise& noise, const TerrainConfig& cfg,
                          int macro_res, float macro_cell, glm::vec2 axis,
                          float margin_frac) {
    const int margin = std::max(
        1, static_cast<int>(std::lround(margin_frac * static_cast<float>(macro_res - 1))));
    const int sres = macro_res + 2 * margin;
    const size_t n = static_cast<size_t>(sres) * static_cast<size_t>(sres);
    std::vector<float> uplift(n);
    std::vector<float> lithology(n);
    std::vector<float> relief(n);
    const auto srows = row_indices(sres);
    const auto p_km_at = [&](int x, int z) {
        const float wx = -cfg.size_m * 0.5f + static_cast<float>(x - margin) * macro_cell;
        const float wz = -cfg.size_m * 0.5f + static_cast<float>(z - margin) * macro_cell;
        return glm::vec3{wx / 1000.0f, 0.0f, wz / 1000.0f};
    };
    std::for_each(std::execution::par, srows.begin(), srows.end(), [&](int z) {
        for (int x = 0; x < sres; ++x) {
            const size_t i = static_cast<size_t>(z) * sres + x;
            const glm::vec3 p_km = p_km_at(x, z);
            lithology[i] = lithology_at(noise, axis, p_km);
            relief[i] = tectonic_relief(noise, axis, p_km);
        }
    });
    normalize_to_percentile(relief, kInlandReliefPercentile);
    // Semianchura del dominio simulado a través del eje (km): el máximo de
    // |v| sobre el cuadrado.
    const float half_across_km =
        0.5f * static_cast<float>(sres - 1) * macro_cell / 1000.0f
        * (std::abs(axis.x) + std::abs(axis.y));
    std::for_each(std::execution::par, srows.begin(), srows.end(), [&](int z) {
        for (int x = 0; x < sres; ++x) {
            const size_t i = static_cast<size_t>(z) * sres + x;
            // Frente sinuoso: el warp lo saca de la recta (entrantes y
            // salientes del frente de montaña a escala de ~8 km).
            const glm::vec3 pw = noise.warp(p_km_at(x, z), 0.8f, 0.12f);
            const float across =
                std::abs(-pw.x * axis.y + pw.z * axis.x) / half_across_km;
            uplift[i] = (1.0f - smoothstep(kInlandFrontStart, kInlandFrontEnd, across))
                      * (kInlandUpliftFloor + (1.0f - kInlandUpliftFloor) * relief[i]);
        }
    });
    return {sres, margin, std::move(uplift), std::move(lithology), {},
            std::vector<float>(static_cast<size_t>(macro_res) * macro_res, 0.0f)};
}

// Hidrología de un mundo sin agua superficial: ninguna lámina, flujo
// unitario (cada celda solo se drena a sí misma para el índice de humedad).
Hydrology sheetless_hydrology(size_t cells) {
    Hydrology h;
    h.water_level.assign(cells, std::numeric_limits<float>::quiet_NaN());
    h.flow.assign(cells, 1.0f);
    h.lake.assign(cells, 0);
    h.whitewater.assign(cells, 0);
    return h;
}

// Recorta al dominio visible (centro `res`² de un grid `sres`² con `margin`
// celdas por borde). Un campo vacío se devuelve vacío.
std::vector<float> crop_center(const std::vector<float>& grid, int sres,
                               int margin, int res) {
    if (grid.empty()) {
        return {};
    }
    std::vector<float> out(static_cast<size_t>(res) * static_cast<size_t>(res));
    for (int z = 0; z < res; ++z) {
        const auto row = grid.begin()
                       + static_cast<std::ptrdiff_t>(static_cast<size_t>(z + margin) * sres
                                                     + static_cast<size_t>(margin));
        std::copy(row, row + res,
                  out.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(z) * res));
    }
    return out;
}

// Priors del LEM según el tipo de mundo. Cada mundo de recorte define los
// suyos en src/terrain/worlds/.
MacroPriors make_priors(const PriorsContext& ctx) {
    switch (ctx.cfg.world) {
        case WorldKind::Island:
            return island_priors(ctx.noise, ctx.cfg, ctx.macro_res, ctx.macro_cell,
                                 ctx.axis);
        case WorldKind::MountainRange: return priors::inland(ctx);
        case WorldKind::Canyon: return canyon_priors(ctx);
        case WorldKind::Dunes: return dunes_priors(ctx);
        case WorldKind::Moon: return moon_priors(ctx);
        case WorldKind::Volcano: return volcano_priors(ctx);
        case WorldKind::Mars: return mars_priors(ctx);
        case WorldKind::Jungle: return jungle_priors(ctx);
        case WorldKind::Fjord: return fjord_priors(ctx);
    }
    return priors::inland(ctx);
}

// Pipeline INVERTIDO (Cordonnier 2016 / FastScape): la forma macro sale de un
// modelo de evolución del paisaje (uplift + stream power a estado
// estacionario → red dendrítica de valles y divisorias reales), y el ruido
// queda como mero detalle de laderas amortiguado por pendiente (Quilez,
// morenoise). El ruido ya no ES la montaña.
void build_base_relief(TerrainData& data, const Noise& noise, const TerrainConfig& cfg) {
    Heightfield& hf = data.height;
    const int res = hf.resolution();
    data.climate.assign(hf.data().size(), 0.5f);

    // ---- Fase A: uplift en grid macro + LEM ----
    const WorldRecipe recipe = recipe_for(cfg.world);
    if (recipe.aeolian_sand) {
        // Erg: sustrato de poco relieve (su propio LEM, a la escala de la
        // llanura) y arena repartida por el motor eólico, que también
        // amplifica a la resolución fina.
        build_erg_relief(data, noise, cfg);
        return;
    }
    const int macro_res = std::clamp(cfg.resolution / 4, 64, 1024);
    const float macro_cell = cfg.size_m / static_cast<float>(macro_res - 1);
    // Orientación tectónica fija por seed: el uplift es ANISÓTROPO
    // (crestas ridged alargadas ~3:1 a lo largo del eje) — cordilleras
    // lineales con espolones, como las reales, en vez de macizos blob.
    const float theta =
        noise.fbm(glm::vec3{7.7f, 0.0f, 13.1f}, 1) * 3.14159f;
    const glm::vec2 axis{std::cos(theta), std::sin(theta)};
    // Viento dominante fijo por seed (independiente del rumbo tectónico, como
    // en la Tierra): activa la precipitación orográfica del LEM — flancos de
    // barlovento diseccionados fino/hondo, sotavento liso con sombra de lluvia.
    const float wind_theta =
        noise.fbm(glm::vec3{41.2f, 0.0f, -17.9f}, 1) * 6.2831853f;
    const glm::vec2 wind{std::cos(wind_theta), std::sin(wind_theta)};
    data.wind = wind;
    MacroPriors priors = make_priors(
        {noise, cfg, macro_res, macro_cell, axis, recipe.sim_margin, wind});
    // El campo de acantilados pasa al TerrainData: el aplanado de costa y
    // la anchura de orilla se anclan en él (exposición+resistencia), no
    // en el sector global de clima (rank 19).
    data.coast_cliff = std::move(priors.cliff);
    // Cota de referencia del macro: en la isla, el nivel de base fluvial del
    // LEM hundido por la transgresión; en un recorte de tierra firme, la
    // altitud real del nivel de base exterior.
    const float datum = recipe.has_ocean ? cfg.sea_level - cfg.coast_flood_m
                                         : cfg.sea_level + cfg.base_altitude_m;
    // El uplift acumulado dobla la cota objetivo: la incisión del propio LEM
    // rebaja hasta dejar cumbres del orden de mountain_height. Un mundo con
    // motor de relieve propio (volcán) ya trae el macro simulado.
    const float uplift_total_m = 2.0f * cfg.mountain_height_m;
    std::vector<float> macro_h;
    if (!priors.relief.empty()) {
        macro_h = std::move(priors.relief);
        data.lem_stats = std::move(priors.relief_stats);
    } else {
        macro_h = run_lem(priors.uplift, priors.lithology, priors.res, macro_cell,
                          uplift_total_m, 150, wind, priors.seabed, &data.lem_stats,
                          /*closed_border=*/priors.margin > 0, priors.lem);
    }
    if (recipe.exterior_inflow) {
        data.inflow_m2 = window_inflow_m2(data.lem_stats.drainage_m2, data.lem_stats.receiver,
                                          priors.res, priors.margin, macro_res);
        data.border_sealed = window_sealed_border(data.lem_stats.receiver, priors.res,
                                                  priors.margin, macro_res);
        data.border_pool = window_border_pool(data.lem_stats.filled_m, macro_h, datum,
                                              priors.res, priors.margin, macro_res);
    }
    data.lem_stats.receiver = {};
    data.lem_stats.filled_m = {};
    data.strata = strata_to_world(priors.lem.strata, priors.uplift, uplift_total_m, datum,
                                  priors.res, priors.margin, macro_res);
    if (priors.margin > 0) {
        const auto crop = [&](const std::vector<float>& grid) {
            return crop_center(grid, priors.res, priors.margin, macro_res);
        };
        macro_h = crop(macro_h);
        priors.lithology = crop(priors.lithology);
        data.lem_stats.alluvium_m = crop(data.lem_stats.alluvium_m);
        data.lem_stats.rain = crop(data.lem_stats.rain);
        data.lem_stats.denudation = crop(data.lem_stats.denudation);
        data.lem_stats.drainage_m2 = crop(data.lem_stats.drainage_m2);
        priors.surface_age_yr = crop(priors.surface_age_yr);
        priors.ground_heat_c = crop(priors.ground_heat_c);
    }
    data.surface_age_yr = std::move(priors.surface_age_yr);
    data.ground_heat_c = std::move(priors.ground_heat_c);
    // La litología pasa al TerrainData: la paleta del render tiñe la roca por
    // formación REAL (la misma que el LEM talló), no por un ruido inventado.
    data.lithology = std::move(priors.lithology);
    data.litho_res = macro_res;
    if (!data.strata.empty()) {
        // Con serie estratificada, la formación en planta es la capa que
        // aflora en la superficie final del LEM.
        data.lithology.resize(macro_h.size());
        for (size_t i = 0; i < macro_h.size(); ++i) {
            data.lithology[i] = data.strata.at(datum + macro_h[i], i).lith;
        }
    }

    // ---- Fase B: amplificación bicúbica + colinillas ----
    const float to_macro = static_cast<float>(macro_res - 1) / static_cast<float>(res - 1);
    // Enterramiento por aluvión: el sedimento que el LEM depositó rellena el
    // valle y entierra la rugosidad de la roca. El ruido de detalle (que solo
    // modula el relieve) se atenúa con el espesor: sin esto abría cubetas
    // sobre los fondos llanos y cada una acababa siendo un lago-charco.
    // e-folding de kBuryDepthM metros de aluvión.
    constexpr float kBuryDepthM = 3.0f;
    const std::vector<float> alluvium = data.lem_stats.alluvium_m;
    const auto alluvium_burial = [&](int x, int z) {
        if (alluvium.empty()) {
            return 1.0f;
        }
        const float a = std::max(0.0f, sample_bicubic(alluvium, macro_res,
                                                      static_cast<float>(x) * to_macro,
                                                      static_cast<float>(z) * to_macro));
        return std::exp(-a / kBuryDepthM);
    };
    const auto rows = row_indices(res);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const glm::vec3 p_km{hf.world_x(x) / 1000.0f, 0.0f, hf.world_z(z) / 1000.0f};
            const CoastSample cs = coast_at(noise, cfg, p_km);
            data.climate[static_cast<size_t>(z) * res + static_cast<size_t>(x)] =
                cs.climate;

            // El macro ya viene en metros con pendientes físicas.
            const float macro = sample_bicubic(
                macro_h, macro_res, static_cast<float>(x) * to_macro,
                static_cast<float>(z) * to_macro);

            // N2 costa emergente: el macro ya trae el fondo marino simulado
            // (con signo) — la caída analítica al mar ha muerto. La
            // TRANSGRESIÓN hunde el nivel de base fluvial del LEM unos metros
            // bajo el mar: los valles que gradaron a cota ~0 se AHOGAN (rías,
            // bahías) y las divisorias quedan como cabos. La costa es el
            // corte del relieve erosionado con sea_level, no una función de
            // distancia.
            float h = datum + macro;
            // Colinillas suaves de pradera (el LEM deja las zonas de poco
            // uplift casi planas; esto les da su ondulación). Puerta por
            // TIERRA REAL (cota sobre el mar, no prior): el fondo marino y la
            // franja de playa quedan sin ondular. En los sectores de tierras
            // bajas (misma máscara que el uplift de Fase A) se amortiguan: a
            // plena amplitud cerraban cubetas de 5-15 m y la llanura se
            // llenaba de lagos-charco con forma de burbuja.
            const float lowland = smoothstep(
                0.52f, 0.70f,
                noise.fbm(p_km * 0.09f + glm::vec3{-88.4f, 0.0f, 27.6f}, 2)
                        * 0.5f + 0.5f);
            const float land = smoothstep(2.0f, 14.0f, h - cfg.sea_level);
            const float bury = alluvium_burial(x, z);
            if (recipe.hillslope_noise) {
                h += bury * land * (1.0f - 0.65f * lowland)
                   * noise.fbm(p_km * 0.35f + glm::vec3{11.3f, 0.0f, -6.1f}, 3)
                   * cfg.base_height_m;
            }
            hf.at(x, z) = h;
        }
    });

    // ---- Detalle de laderas amortiguado por pendiente ----
    // Máximo en pendiente media (laderas), casi nulo en fondos de valle
    // (deposición) y en paredes (roca lisa): el detalle no delata el ruido.
    if (!recipe.slope_detail || !recipe.hillslope_noise) {
        return;
    }
    const std::vector<float> base(hf.data());
    const float inv_cell = 1.0f / hf.cell_size();
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        if (z < 1 || z >= res - 1) {
            return;
        }
        for (int x = 1; x < res - 1; ++x) {
            const size_t i = static_cast<size_t>(z) * res + static_cast<size_t>(x);
            const float slope = std::max(
                std::abs(base[i + 1] - base[i - 1]),
                std::abs(base[i + static_cast<size_t>(res)]
                         - base[i - static_cast<size_t>(res)]))
                * 0.5f * inv_cell;
            const float amp = alluvium_burial(x, z) * 32.0f
                            * glm::clamp(slope / 0.12f, 0.0f, 1.0f)
                            / (1.0f + 10.0f * slope * slope);
            if (amp < 0.5f) {
                continue;
            }
            // Pocas octavas y longitud de onda larga: la amplitud amortigua,
            // pero es el GRADIENTE de las octavas finas lo que crea paredes.
            const glm::vec3 p_km{hf.world_x(x) / 1000.0f, 0.0f, hf.world_z(z) / 1000.0f};
            hf.data()[i] +=
                amp * noise.fbm(p_km * 0.8f + glm::vec3{-71.6f, 0.0f, 33.9f}, 3);
        }
    });
}

// Paredones estratificados: en laderas ya muy empinadas la altura se remapea
// hacia bancos casi horizontales separados por saltos verticales (estratos).
// Crea paredes rocosas con cornisas donde el LEM ya puso pendiente — cumbres,
// gargantas y caras de acantilado — sin tocar valles ni praderas. Se aplica
// DESPUÉS de la erosión térmica para que el talus no desmoche los saltos.
void sharpen_crags(Heightfield& hf, const Noise& noise) {
    const int res = hf.resolution();
    const float inv_cell = 1.0f / hf.cell_size();
    const std::vector<float> base(hf.data());
    const auto rows = row_indices(res);
    // Los estratos NO pintan la alta montaña: allí la nieve remarca cada
    // banco (saltos oscuros, bancos blancos) y el patrón periódico domina
    // toda la cumbre. Se desvanecen hacia arriba y quedan para los riscos
    // de media ladera y los acantilados costeros.
    const float max_h = *std::max_element(base.begin(), base.end());
    const float fade_lo = 0.55f * max_h;
    const float fade_hi = 0.75f * max_h;

    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        if (z < 1 || z >= res - 1) {
            return;
        }
        for (int x = 1; x < res - 1; ++x) {
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(res)
                           + static_cast<size_t>(x);
            const float slope = std::max(
                std::abs(base[i + 1] - base[i - 1]),
                std::abs(base[i + static_cast<size_t>(res)]
                         - base[i - static_cast<size_t>(res)]))
                * 0.5f * inv_cell;
            // Solo pendiente de roca: arranca a ~35° y es plena a ~48°. El
            // peso suave evita costuras con el terreno que queda intacto.
            const float sw = smoothstep(0.70f, 1.10f, slope)
                           * (1.0f - smoothstep(fade_lo, fade_hi, base[i]));
            if (sw < 0.02f) {
                continue;
            }
            const glm::vec3 p_km{hf.world_x(x) / 1000.0f, 0.0f,
                                 hf.world_z(z) / 1000.0f};
            // Máscara de afloramiento: los estratos salen en RODALES (crestas
            // y frentes concretos), no en manta sobre toda la montaña — en
            // manta la vista aérea era un moiré de bancales artificial.
            const float outcrop = smoothstep(
                0.58f, 0.76f,
                noise.fbm(p_km * 0.9f + glm::vec3{27.9f, 0.0f, -52.1f}, 2)
                        * 0.5f + 0.5f);
            const float w = sw * outcrop;
            if (w < 0.02f) {
                continue;
            }
            // Espesor de estrato variable y buzamiento REAL: un desnivel
            // lento de ±45 m inclina y desplaza las capas entre espolones —
            // sin él los bancos eran curvas de nivel globales y toda la
            // montaña se leía como una tarta de pisos.
            const float spacing = 55.0f
                * (1.0f + 0.35f * noise.perlin(p_km * 0.4f
                                               + glm::vec3{61.7f, 0.0f, -24.3f}));
            const float dip = 30.0f
                * noise.perlin(p_km * 0.25f + glm::vec3{33.1f, 0.0f, -78.2f})
                + 15.0f
                * noise.perlin(p_km * 0.9f + glm::vec3{-9.4f, 0.0f, 47.6f})
                // Componente media: rompe los anillos concéntricos que las
                // capas dibujaban alrededor de las cumbres cónicas.
                + 9.0f
                * noise.perlin(p_km * 2.4f + glm::vec3{72.3f, 0.0f, 14.8f});
            const float hh = base[i] + dip;
            const float band = std::floor(hh / spacing);
            const float t = hh / spacing - band;
            // Gain: aplasta el banco y concentra el salto en el centro del
            // estrato. Desplazamiento acotado a ~spacing/2 — no crea picos.
            const float shelf = smoothstep(0.38f, 0.62f, t);
            const float target = (band + shelf) * spacing - dip;
            hf.data()[i] = glm::mix(base[i], target, 0.38f * w);
        }
    });
}

// Playas: la franja baja junto al mar se comprime SOLO donde la costa es de
// perfil bajo (poca exposición al oleaje o roca blanda, campo coast_cliff) —
// en un frente acantilado casi no se aplana (costa abrupta tipo Escocia), en
// la costa abrigada/blanda el sedimento se acumula y la playa sale ancha y
// llana. Antes esto lo decidía el sector global de clima (banding, rank 19).
void shape_coast(TerrainData& data, const TerrainConfig& cfg) {
    Heightfield& hf = data.height;
    const float band = cfg.coast_flatten_band_m;
    const int res = hf.resolution();
    const std::vector<float> original(hf.data());
    const float inv_cell = 1.0f / hf.cell_size();
    const float to_macro = static_cast<float>(data.litho_res - 1)
                         / static_cast<float>(res - 1);
    const auto rows = row_indices(res);

    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        if (z < 1 || z >= res - 1) {
            return;
        }
        for (int x = 1; x < res - 1; ++x) {
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(res)
                           + static_cast<size_t>(x);
            const float rel = original[i] - cfg.sea_level;
            if (rel <= 0.0f || rel >= band) {
                continue;
            }
            const float slope = std::max(
                std::abs(original[i + 1] - original[i - 1]),
                std::abs(original[i + static_cast<size_t>(res)]
                         - original[i - static_cast<size_t>(res)]))
                * 0.5f * inv_cell;
            const float keep = smoothstep(0.35f, 0.7f, slope);
            if (keep >= 1.0f) {
                continue;
            }
            const float t = rel / band;
            // Quintic de Perlin: C2-continua en ambos extremos — sin cambio
            // de rasante donde acaba la playa.
            const float ease = t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
            const float cliff = glm::clamp(
                sample_bicubic(data.coast_cliff, data.litho_res,
                               static_cast<float>(x) * to_macro,
                               static_cast<float>(z) * to_macro),
                0.0f, 1.0f);
            // Rango calibrado al look previo (el factor de clima promediaba
            // ~0.7): con 0.9·(1-cliff) el aplanado saturaba a 1 en toda la
            // costa baja y los ríos quedaban perchados sobre llanuras a ras
            // de mar.
            const float strength =
                cfg.coast_flatten_strength * (0.25f + 0.6f * (1.0f - cliff));
            const float compress =
                1.0f - glm::min(strength, 1.0f) * (1.0f - ease) * (1.0f - keep);
            hf.data()[i] = cfg.sea_level + rel * compress;
        }
    });
}

// Materiales: lechos bajo el agua, orillas por régimen de oleaje y, tierra
// adentro, ecología física (ecology.h): nieve estacional, canchal, roca donde
// no hay suelo, bosque y pradera por temperatura, agua y suelo.
// `talus_m` (espesor de derrubio de rockfall_talus, vacío = sin canchales)
// marca las pedreras: Gravel fuera de la banda litoral.
constexpr float kScreeMinDepthM = 0.3f; // menos: derrubio disperso bajo suelo
constexpr float kScreeMaxSlope = 1.0f;  // más empinado ya es la pared misma
void classify_materials(TerrainData& data, const Noise& noise,
                        const CoastExposure& coast,
                        const std::vector<float>& talus_m) {
    const auto& cfg = data.config;
    const auto& hf = data.height;
    const int res = hf.resolution();
    data.material.assign(static_cast<size_t>(res) * static_cast<size_t>(res),
                         Material::Grass);
    data.forest_density.assign(data.material.size(), 0.0f);

    const float threshold_flow = cfg.river_flow_threshold
                               * (static_cast<float>(res) * static_cast<float>(res))
                               / (1024.0f * 1024.0f);
    const auto rows = row_indices(res);

    // Clima físico: la nieve y el bosque ya no son cotas de corte (antes, la
    // nieve a 0.60·cumbre y el bosque a nieve − 150 m). La temperatura sale
    // de la cota con el gradiente ambiental; la lluvia, de la advección
    // orográfica sobre el relieve final (data.precipitation); la humedad
    // del suelo, del TWI; la radiación, de la luz horneada.
    data.max_height_m = *std::max_element(hf.data().begin(), hf.data().end());
    data.snow_line_m = cfg.snow_line_m;  // referencia de la paleta
    data.treeline_m = cfg.treeline_m;
    const EcoClimate climate = make_eco_climate(cfg);
    const EcoProbe probe(data, topographic_wetness(hf, data.hydrology.flow));
    const float rock_dither_per_km =
        1000.0f / std::max(kRockDitherWaveM, kRockDitherMinCells * hf.cell_size());

    // Máscara de ribera: agua interior dilatada ~4 celdas. Los ríos y lagos
    // concentran humedad → bosque de galería a su alrededor.
    std::vector<std::uint8_t> riparian(data.hydrology.water_level.size(), 0);
    for (size_t i = 0; i < riparian.size(); ++i) {
        riparian[i] = std::isnan(data.hydrology.water_level[i]) ? 0 : 1;
    }
    std::vector<std::uint8_t> dilated(riparian.size());
    // Orilla desnuda (iter. 10): solo la primera corona junto al agua. Con la
    // ribera entera (2 coronas) el limo flanqueaba un cauce de 2 celdas con
    // 2 celdas por lado y el río se leía como una pista de grava con un hilo
    // de agua; la segunda corona queda para el bosque de galería.
    std::vector<std::uint8_t> bank;
    for (int pass = 0; pass < 2; ++pass) {
        std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
            for (int x = 0; x < res; ++x) {
                const size_t i = static_cast<size_t>(z) * static_cast<size_t>(res)
                               + static_cast<size_t>(x);
                std::uint8_t v = riparian[i];
                for (int dz = -1; dz <= 1 && !v; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = x + dx;
                        const int nz = z + dz;
                        if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                            continue;
                        }
                        if (riparian[static_cast<size_t>(nz) * res + nx]) {
                            v = 1;
                            break;
                        }
                    }
                }
                dilated[i] = v;
            }
        });
        std::swap(riparian, dilated);
        if (pass == 0) {
            bank = riparian;
        }
    }
    // Bioma por celda (biome_field.h): clasificación de Whittaker del clima
    // de cada celda; su tope de dosel limita el bosque de la ecología.
    const BiomeMapper biomes(data, climate);
    data.biome.assign(data.material.size(), Biome::TemperateForest);

    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(res)
                           + static_cast<size_t>(x);
            const float h = hf.at(x, z);
            const glm::vec3 n = hf.normal_at(x, z);
            const float slope =
                std::sqrt(std::max(0.0f, 1.0f - n.y * n.y)) / std::max(n.y, 1e-3f);

            const glm::vec3 p_km{hf.world_x(x) / 1000.0f, 0.0f, hf.world_z(z) / 1000.0f};

            const float wl = data.hydrology.water_level[i];

            // Tipo de orilla por energía de oleaje (Agua v2 paso 8). La banda
            // de arena uniforme se sustituye por 4 regímenes físicos:
            //   E alta + pendiente → grava/cantos (costa expuesta batida)
            //   E alta + llano     → playa disipativa (ancha con aporte)
            //   E baja  + aporte   → marisma (sedimento fino sin resaca)
            //   E baja  sin aporte → roca lamida (nada deposita arena)
            Material shore_m = Material::Grass;
            bool is_shore = false;
            if (coast.shore_band[i] && h > cfg.sea_level) {
                const float e = coast.wave_energy[i];
                const float supply = coast.river_supply[i];
                const float rel = h - cfg.sea_level;
                // Anchura f(E, aporte, perfil de costa): NUNCA por debajo de
                // la banda original (factor >= 1). La base ya no la pone el
                // sector global de clima (banding, rank 19) sino el campo de
                // acantilado local: frente acantilado → orla estrecha de
                // roca/grava; costa baja → playa con toda su banda.
                const float cliff_here = glm::clamp(
                    sample_bicubic(
                        data.coast_cliff, data.litho_res,
                        static_cast<float>(x)
                            * static_cast<float>(data.litho_res - 1)
                            / static_cast<float>(res - 1),
                        static_cast<float>(z)
                            * static_cast<float>(data.litho_res - 1)
                            / static_cast<float>(res - 1)),
                    0.0f, 1.0f);
                const float width_m =
                    (4.0f + (cfg.beach_band_m - 2.0f) * (1.0f - cliff_here))
                    * cfg.shore_width_scale
                    * (1.0f + 0.90f * e + 0.50f * supply);
                // Sin filtro de pendiente en la puerta (feedback 2026-07-08):
                // los montículos empinados de la playa caían al clasificador
                // general y salían de HIERBA entre la arena. Criterio físico:
                // por encima del ángulo de reposo de la arena seca (~33°,
                // tan≈0.65) nada suelto se sostiene → roca; por debajo, el
                // régimen de oleaje decide como siempre.
                if (rel < width_m) {
                    is_shore = true;
                    if (slope >= 0.65f) {
                        shore_m = Material::Rock;
                    } else if (e > 0.45f) {
                        shore_m = slope > 0.18f ? Material::Gravel
                                                : Material::Sand;
                    } else if (e < 0.16f && supply > 0.78f && slope < 0.10f
                               && rel < 0.8f) {
                        // Marisma SOLO en estuarios muy abrigados y con mucho
                        // aporte (feedback 2026-07-08: salía demasiado verde en
                        // la orilla; re-endurecido 2026-07-13 −20%: el N2 llenó
                        // la costa de rías abrigadas y el régimen se disparaba
                        // en cinturón continuo). El resto pasa a arena.
                        shore_m = Material::Marsh;
                    } else if (supply > 0.30f) {
                        shore_m = Material::Sand;
                    } else if (rel < 3.5f) {
                        shore_m = Material::Rock;
                    } else {
                        // Trasplaya abrigada: arena continua. Dejarla caer al
                        // clasificador general metía HIERBA en mitad de la
                        // playa (regresión visual del primer intento).
                        shore_m = Material::Sand;
                    }
                    // Ribera de río o lago dentro de la banda litoral: nunca
                    // grava/roca — el cauce conserva su orilla de arena (la
                    // marisma de desembocadura sí es deseada). Sin esto los
                    // últimos metros de los ríos quedaban flanqueados de
                    // bloques grises.
                    if (riparian[i] && (shore_m == Material::Gravel
                                        || shore_m == Material::Rock)) {
                        shore_m = Material::Sand;
                    }
                }
            }

            Material m = Material::Grass;
            data.biome[i] = biomes.zonal(x, z);
            if (h <= cfg.sea_level) {
                m = Material::Seabed;
            } else if (!std::isnan(wl) && h < wl - 0.05f) {
                // Sumergido bajo lago o río: lecho, nunca hierba/bosque.
                m = data.hydrology.flow[i] >= threshold_flow ? Material::RiverBed
                                                             : Material::LakeBed;
            } else if (is_shore) {
                m = shore_m;
            } else if (bank[i] && slope < 0.35f
                       && h < 50.0f + 24.0f * noise.fbm(
                              p_km * 2.5f + glm::vec3{12.4f, 0.0f, -63.8f}, 2)) {
                // Orilla de lago/río de tierras bajas: franja de arena/limo.
                // Sin ella el agua cortaba la hierba a ras y los lagos de
                // pradera parecían pegados encima del prado. Umbral de cota con
                // jitter espacial (~26..74 m) en vez del corte duro en 60 m
                // (auditoría 2026-07-09): dos lagos a cotas parecidas ya no
                // lucen uno con anillo de arena y el otro sin.
                m = Material::Sand;
            } else {
                // Ecología física (ecology.h): nieve estacional por balance
                // temperatura-lluvia-radiación, roca donde el suelo no llega a
                // formarse (denudación ≥ producción o pendiente sobre la
                // crítica), bosque por temperatura, balance hídrico, viento y
                // suelo. El ruido solo perturba microclima, borde de bosque
                // y el reparto roca/hierba dentro de la fracción física.
                EcoInputs in = probe.inputs_at(x, z);
                if (riparian[i]) {
                    // Orilla de agua dulce: depósito de ribera (dique, llanura
                    // de inundación) a escala de la propia orilla, más fina que
                    // la ladera de ~20 m: la pared de una garganta no le quita
                    // el suelo al banco que hay a sus pies.
                    in.riparian = 1.0f;
                    in.slope = std::min(in.slope, slope);
                    in.alluvium_m += kBankDepositM;
                }
                in.phreatic = biomes.riparian_at(i);
                in.jitter =
                    noise.fbm(p_km * 1.7f + glm::vec3{7.3f, 0.0f, 91.4f}, 3);
                in.edge = noise.fbm(p_km * 0.45f + glm::vec3{14.3f, 0.0f, -7.2f},
                                    3, 2.0f, 0.48f);
                const EcoCell eco = evaluate_ecology(in, climate);
                const BiomeMapper::Cell site = biomes.classify(x, z, eco, in);
                data.biome[i] = site.biome;
                if (eco.snow_margin_c > 0.0f) {
                    m = Material::Snow;
                } else if (!talus_m.empty() && talus_m[i] >= kScreeMinDepthM
                           && slope < kScreeMaxSlope && !riparian[i]) {
                    // Canchal: derrubio de desprendimiento al pie de la pared,
                    // demasiado activo para que agarre suelo o vegetación. En
                    // la ribera el río se lo lleva (y la orilla sigue de arena).
                    m = Material::Gravel;
                } else if (eco.rock_frac
                           > 0.5f + kRockDitherAmp * noise.fbm(
                                 p_km * rock_dither_per_km + glm::vec3{-51.7f, 0.0f, 23.9f},
                                 2)) {
                    // Afloramiento: la fracción de roca es continua; un ruido
                    // isótropo de ~25 m reparte esa fracción en manchas (como
                    // un pedregal con céspedes), no en rayas de una celda.
                    m = Material::Rock;
                } else {
                    // GRADIENTE, no binario: la densidad crece suave a través
                    // del umbral; el material solo etiqueta el núcleo denso.
                    data.forest_density[i] = site.forest;
                    if (site.forest > 0.5f) {
                        m = Material::Forest;
                    }
                }
            }
            if (m == Material::Marsh) {
                data.biome[i] = Biome::Wetland;  // marisma: humedal litoral
            }
            data.material[i] = m;
        }
    });

    // Déficit hídrico en el grid de precipitación (lo muestrea la paleta para
    // el agostado de la hierba): la misma física, sin perturbaciones.
    const int pres = data.precip_res;
    if (pres >= 2) {
        data.dryness.assign(static_cast<size_t>(pres) * static_cast<size_t>(pres), 0.3f);
        const auto prows = row_indices(pres);
        const float to_fine =
            static_cast<float>(res - 1) / static_cast<float>(pres - 1);
        std::for_each(std::execution::par, prows.begin(), prows.end(), [&](int gz) {
            const int z = std::min(static_cast<int>(std::lround(gz * to_fine)), res - 1);
            for (int gx = 0; gx < pres; ++gx) {
                const int x =
                    std::min(static_cast<int>(std::lround(gx * to_fine)), res - 1);
                const size_t i = static_cast<size_t>(z) * static_cast<size_t>(res)
                               + static_cast<size_t>(x);
                EcoInputs in = probe.inputs_at(x, z);
                in.riparian = riparian[i] ? 1.0f : 0.0f;
                in.phreatic = biomes.riparian_at(i);
                data.dryness[static_cast<size_t>(gz) * static_cast<size_t>(pres)
                             + static_cast<size_t>(gx)] =
                    evaluate_ecology(in, climate).dryness;
            }
        });
    }

    // Anti-dithering de orilla (N0c, feedback 2026-07-08): los umbrales de
    // régimen (e≈0.45, aporte≈0.30, pendiente) flickean celda a celda y
    // dejaban miles de celdas de orilla aisladas. Filtro de moda 3×3 SOLO
    // entre materiales de orilla dentro de la banda litoral — el sorting de
    // sedimento real es espacialmente coherente; la montaña no se toca.
    {
        const auto shore_slot = [](Material m) -> int {
            switch (m) {
                case Material::Sand: return 0;
                case Material::Gravel: return 1;
                case Material::Marsh: return 2;
                case Material::Rock: return 3;
                default: return -1;
            }
        };
        const Material slot_mat[4] = {Material::Sand, Material::Gravel,
                                      Material::Marsh, Material::Rock};
        // Dos pasadas: la primera consolida las celdas sueltas, la segunda
        // las cadenas diagonales que la primera convierte en sueltas.
        for (int pass = 0; pass < 2; ++pass) {
            const std::vector<Material> before(data.material);
            std::for_each(std::execution::par, rows.begin(), rows.end(),
                          [&](int z) {
                if (z < 1 || z >= res - 1) {
                    return;
                }
                for (int x = 1; x < res - 1; ++x) {
                    const size_t i =
                        static_cast<size_t>(z) * static_cast<size_t>(res)
                        + static_cast<size_t>(x);
                    // Las riberas de agua dulce mantienen su arena (regla A1):
                    // la moda del entorno no puede devolverles grava/roca.
                    if (!coast.shore_band[i] || riparian[i]
                        || shore_slot(before[i]) < 0) {
                        continue;
                    }
                    int counts[4] = {};
                    int own4 = 0; // vecinas 4-conexas del MISMO material
                    for (int dz = -1; dz <= 1; ++dz) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dz == 0) {
                                continue;
                            }
                            const size_t ni =
                                static_cast<size_t>(z + dz)
                                    * static_cast<size_t>(res)
                                + static_cast<size_t>(x + dx);
                            const int s = coast.shore_band[ni]
                                              ? shore_slot(before[ni])
                                              : -1;
                            if (s >= 0) {
                                ++counts[s];
                                if (before[ni] == before[i]
                                    && (dx == 0 || dz == 0)) {
                                    ++own4;
                                }
                            }
                        }
                    }
                    int best = 0;
                    for (int s = 1; s < 4; ++s) {
                        if (counts[s] > counts[best]) {
                            best = s;
                        }
                    }
                    // Celda sin continuidad 4-conexa (suelta o en cadena
                    // diagonal punteada) rodeada de mayoría clara → se une.
                    // Bordes legítimos entre regímenes (own4 >= 1) no se tocan.
                    if (own4 == 0 && counts[best] >= 3
                        && slot_mat[best] != before[i]) {
                        data.material[i] = slot_mat[best];
                    }
                }
            });
        }
    }
}

// Iluminación precomputada del terreno FINAL (sol fijo, decisión Rodrigo
// 2026-07-09): sombra arrojada (una montaña oscurece a su vecina) + AO de cielo
// (valles y pies de acantilado se asientan). "No fakear": ambas salen de la
// geometría real por ray-march del heightfield. Se hornea con el sol canónico
// (kSunAzimuthDeg/kSunAltitudeDeg = default del panel). Grid de luz a resolución
// reducida (<=1024): son campos de baja frecuencia y el vértice los muestrea
// bilineal — ahorra ~16x el ray-march a 4096² sin pérdida visible.
void compute_lighting(TerrainData& data, const TerrainConfig& cfg) {
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    const int lres = std::min(res, 1024);
    if (lres < 2) {
        return;
    }
    const size_t ln = static_cast<size_t>(lres) * static_cast<size_t>(lres);
    const float half = cfg.size_m * 0.5f;
    const float lcell = cfg.size_m / static_cast<float>(lres - 1);

    // Altura muestreada en el grid de luz (una vez; el ray-march lee de aquí).
    std::vector<float> lh(ln);
    const auto lrows = row_indices(lres);
    std::for_each(std::execution::par, lrows.begin(), lrows.end(), [&](int z) {
        for (int x = 0; x < lres; ++x) {
            const float wx = -half + static_cast<float>(x) * lcell;
            const float wz = -half + static_cast<float>(z) * lcell;
            lh[static_cast<size_t>(z) * lres + x] = hf.sample(wx, wz);
        }
    });
    const float max_h = *std::max_element(lh.begin(), lh.end());

    static_assert(WorldRecipe{}.sun_altitude_deg == kSunAltitudeDeg);
    const float sun_az = kSunAzimuthDeg * 3.14159265f / 180.0f;
    const float sun_alt =
        recipe_for(cfg.world).sun_altitude_deg * 3.14159265f / 180.0f;
    const float sx = std::cos(sun_az); // dirección horizontal HACIA el sol
    const float sz = std::sin(sun_az);
    const float tan_alt = std::tan(sun_alt);

    const auto sample_lh = [&](float fx, float fz) -> float {
        fx = glm::clamp(fx, 0.0f, static_cast<float>(lres - 1));
        fz = glm::clamp(fz, 0.0f, static_cast<float>(lres - 1));
        const int x0 = std::min(static_cast<int>(fx), lres - 2);
        const int z0 = std::min(static_cast<int>(fz), lres - 2);
        const float tx = fx - static_cast<float>(x0);
        const float tz = fz - static_cast<float>(z0);
        const float h00 = lh[static_cast<size_t>(z0) * lres + x0];
        const float h10 = lh[static_cast<size_t>(z0) * lres + x0 + 1];
        const float h01 = lh[static_cast<size_t>(z0 + 1) * lres + x0];
        const float h11 = lh[static_cast<size_t>(z0 + 1) * lres + x0 + 1];
        return (h00 * (1.0f - tx) + h10 * tx) * (1.0f - tz)
             + (h01 * (1.0f - tx) + h11 * tx) * tz;
    };

    data.shadow.assign(ln, 1.0f);
    data.sky_ao.assign(ln, 1.0f);
    data.light_res = lres;

    constexpr int kAoDirs = 8;
    std::for_each(std::execution::par, lrows.begin(), lrows.end(), [&](int z) {
        for (int x = 0; x < lres; ++x) {
            const size_t i = static_cast<size_t>(z) * lres + x;
            const float h0 = lh[i];

            // Sombra arrojada: marcha hacia el sol; si algún relieve supera la
            // línea del rayo (h0 + dist·tan(alt)), la celda queda en sombra.
            float shadow = 1.0f;
            for (int s = 1; s <= 900; ++s) {
                const float fx = static_cast<float>(x) + sx * s;
                const float fz = static_cast<float>(z) + sz * s;
                if (fx < 0.0f || fz < 0.0f || fx > lres - 1 || fz > lres - 1) {
                    break;
                }
                const float ray_h = h0 + tan_alt * (static_cast<float>(s) * lcell);
                if (ray_h > max_h) {
                    break; // el rayo va por encima de todo relieve: al sol
                }
                if (sample_lh(fx, fz) > ray_h + 0.5f) {
                    shadow = 0.0f;
                    break;
                }
            }
            data.shadow[i] = shadow;

            // AO de cielo: por 8 azimutes, ángulo de horizonte máximo (relieve
            // que tapa el cielo). AO = 1 − media de sin(horizonte).
            float occ = 0.0f;
            for (int d = 0; d < kAoDirs; ++d) {
                const float a = 6.2831853f * static_cast<float>(d)
                              / static_cast<float>(kAoDirs);
                const float dx = std::cos(a);
                const float dz = std::sin(a);
                float max_tan = 0.0f;
                for (int s = 1; s <= 40; ++s) {
                    const float fx = static_cast<float>(x) + dx * s;
                    const float fz = static_cast<float>(z) + dz * s;
                    if (fx < 0.0f || fz < 0.0f || fx > lres - 1 || fz > lres - 1) {
                        break;
                    }
                    const float dh = sample_lh(fx, fz) - h0;
                    if (dh > 0.0f) {
                        max_tan = std::max(max_tan,
                                           dh / (static_cast<float>(s) * lcell));
                    }
                }
                occ += max_tan / std::sqrt(1.0f + max_tan * max_tan);
            }
            data.sky_ao[i] =
                glm::clamp(1.0f - occ / static_cast<float>(kAoDirs), 0.0f, 1.0f);
        }
    });

    // Penumbra "baked" tipo UE (feedback 2026-07-10 "sombra real, lo más
    // parecido a Unreal pero baked"): la sombra arrojada es dura por celda de
    // luz; un box-blur separable la ablanda a ~2 celdas (~20 m de penumbra), el
    // sello del baked de Lightmass. El núcleo en sombra se mantiene; solo los
    // bordes degradan. Se difumina también el AO para quitar el moteado del
    // horizonte discreto (8 direcciones).
    {
        constexpr int kBlurR = 1;
        std::vector<float> tmp(ln, 0.0f);
        const auto blur_field = [&](std::vector<float>& field, int passes) {
            for (int pass = 0; pass < passes; ++pass) {
                std::for_each(std::execution::par, lrows.begin(), lrows.end(),
                              [&](int z) {
                    for (int x = 0; x < lres; ++x) {
                        float acc = 0.0f;
                        int cnt = 0;
                        for (int dx = -kBlurR; dx <= kBlurR; ++dx) {
                            const int nx = x + dx;
                            if (nx < 0 || nx >= lres) {
                                continue;
                            }
                            acc += field[static_cast<size_t>(z) * lres + nx];
                            ++cnt;
                        }
                        tmp[static_cast<size_t>(z) * lres + x] = acc / cnt;
                    }
                });
                std::for_each(std::execution::par, lrows.begin(), lrows.end(),
                              [&](int z) {
                    for (int x = 0; x < lres; ++x) {
                        float acc = 0.0f;
                        int cnt = 0;
                        for (int dz = -kBlurR; dz <= kBlurR; ++dz) {
                            const int nz = z + dz;
                            if (nz < 0 || nz >= lres) {
                                continue;
                            }
                            acc += tmp[static_cast<size_t>(nz) * lres + x];
                            ++cnt;
                        }
                        field[static_cast<size_t>(z) * lres + x] = acc / cnt;
                    }
                });
            }
        };
        blur_field(data.shadow, 1); // penumbra FINA (sombra dura/realista, feedback 2026-07-10)
        blur_field(data.sky_ao, 1); // solo alisa el moteado del horizonte discreto
    }
}

// Relieve de la trasplaya: la arena que los materiales han puesto en la banda
// batida, levantada por el viento (foredune.h). Va al final porque necesita
// saber dónde hay arena y dónde vegetación; los materiales no cambian.
void raise_foredunes(TerrainData& data) {
    constexpr int kChannelClearCells = 5; // el cauce y su orilla quedan libres
    const int res = data.height.resolution();
    const std::size_t n = data.height.data().size();
    ForeduneInput in;
    in.sea_level = data.config.sea_level;
    in.wind = data.wind;
    in.sea.resize(n);
    in.sand.resize(n);
    in.anchor.resize(n);
    in.keep.assign(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        const Material m = data.material[i];
        in.sea[i] = data.height.data()[i] <= data.config.sea_level ? 1 : 0;
        in.sand[i] = m == Material::Sand && data.wave_energy[i] > 0.0f ? 1 : 0;
        in.anchor[i] = m == Material::Grass || m == Material::Forest ? 1 : 0;
        if (std::isnan(data.hydrology.water_level[i])) {
            continue;
        }
        const int cx = static_cast<int>(i % static_cast<std::size_t>(res));
        const int cz = static_cast<int>(i / static_cast<std::size_t>(res));
        for (int z = std::max(cz - kChannelClearCells, 0);
             z <= std::min(cz + kChannelClearCells, res - 1); ++z) {
            for (int x = std::max(cx - kChannelClearCells, 0);
                 x <= std::min(cx + kChannelClearCells, res - 1); ++x) {
                in.keep[static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                        + static_cast<std::size_t>(x)] = 1;
            }
        }
    }
    in.vigor = marram_vigor;
    build_foredunes(data.height, in);
}

} // namespace

namespace priors {

float lithology(const Noise& noise, glm::vec2 axis, const glm::vec3& p_km) {
    return lithology_at(noise, axis, p_km);
}

float tectonic_relief(const Noise& noise, glm::vec2 axis, glm::vec3 p_km) {
    return terrain::tectonic_relief(noise, axis, p_km);
}

void normalize_to_percentile(std::vector<float>& field, float q) {
    terrain::normalize_to_percentile(field, q);
}

MacroPriors inland(const PriorsContext& ctx) {
    return inland_priors(ctx.noise, ctx.cfg, ctx.macro_res, ctx.macro_cell, ctx.axis,
                         ctx.margin_frac);
}

} // namespace priors

TerrainData generate(const TerrainConfig& cfg,
                     const std::function<void(const char*)>& progress) {
    TerrainData data;
    data.config = cfg;
    data.height = Heightfield(cfg.resolution, cfg.size_m);

    const Noise noise(cfg.seed);
    const auto report = [&progress](const char* phase) {
        if (progress) {
            progress(phase);
        }
    };

    const WorldRecipe recipe = recipe_for(cfg.world);
    std::vector<std::uint8_t> breccia; // mantos de los impactos posteriores
    if (recipe.relief == ReliefEngine::Impacts) {
        report("relieve (impactos)");
        build_moon_relief(data, cfg);
    } else {
        report("relieve (LEM)");
        build_base_relief(data, noise, cfg);
        if (recipe.late_history) {
            report("impactos posteriores");
            breccia = apply_mars_late_impacts(data, cfg);
        }
    }
    const std::vector<float> lem_relief =
        recipe.exterior_inflow ? data.height.data() : std::vector<float>{};
    if (recipe.has_water && recipe.droplet_erosion) {
        report("erosion hidraulica");
        erode(data.height, cfg);
    }
    std::vector<float> rock_crit;
    std::vector<float> repose;
    if (recipe.rock_slope_processes) {
        report("erosion termica");
        // Resistencia por formación a resolución fina: la roca dura sostiene
        // más pendiente que la blanda y su derrubio traba a más reposo. Con
        // serie estratificada, la formación de cada celda es la capa que
        // aflora a su cota y la resistencia es la de esa capa.
        OutcropFields outcrop = outcrop_fields(data.strata, data.height);
        rock_crit = outcrop.lith.empty()
            ? upsample_bilinear(data.lithology, data.litho_res, data.height.resolution())
            : std::move(outcrop.lith);
        repose.resize(rock_crit.size());
        for (size_t i = 0; i < rock_crit.size(); ++i) {
            repose[i] = kD8MeanSteepness * debris_repose_tan(rock_crit[i]);
            rock_crit[i] = kD8MeanSteepness
                         * (outcrop.strength.empty() ? rock_strength_factor(rock_crit[i])
                                                     : outcrop.strength[i]);
        }
        outcrop = {};
        thermal_erode(data.height, cfg.thermal_iterations, cfg.talus_slope, rock_crit);
        for (float& c : rock_crit) {
            c *= cfg.talus_slope; // de factor relativo a tan crítica absoluta
        }
        // Agujas y estratos son retoques del relieve del LEM; el de impactos
        // sale ya con su forma final.
        if (recipe.relief == ReliefEngine::Lem) {
            smooth_peaks(data.height, 2, 1.2f);
        }
        if (recipe.relief == ReliefEngine::Lem && recipe.crag_terraces) {
            sharpen_crags(data.height, noise);
        }
        // Recorta las agujas de un vértice que dejan el LEM/sharpen (feedback
        // 2026-07-08 "vértices extra"): >6 m sobre TODAS las vecinas.
        clamp_spikes(data.height, 6.0f);
    }
    if (recipe.exterior_inflow) {
        keep_trunk_clear(data.height, lem_relief, data.lem_stats.drainage_m2, data.inflow_m2,
                         data.litho_res, kTrunkBankM);
    }
    data.lem_stats.drainage_m2 = {};
    if (recipe.has_ocean) {
        report("costa");
        shape_coast(data, cfg);
    }
    report("hidrologia");
    // Sin agua líquida (Luna) no hay flujo alguno; con lluvia pero sin ríos ni
    // lagos (erg) cada celda conserva su propio aporte para el índice de humedad.
    const size_t hydro_cells = data.height.data().size();
    if (recipe.has_water && recipe.surface_water) {
        data.hydrology = compute_hydrology(
            data.height, cfg, noise,
            crop_boundary_fine(data.inflow_m2, data.border_sealed, data.border_pool,
                               data.litho_res, data.height));
    } else {
        data.hydrology = recipe.has_water ? sheetless_hydrology(hydro_cells)
                                          : dry_hydrology(hydro_cells);
    }
    // Desprendimientos con la red de agua ya hecha: lo que cae a un río, a un
    // lago o a la batida del oleaje se lo lleva el agua (no hay presas de
    // canchal) y la lámina calculada sigue siendo válida.
    // El relieve de impactos no tiene paredes de roca coherente: es brecha y
    // regolito suelto, que la térmica ya deja en su ángulo de reposo.
    std::vector<float> talus_m;
    if (recipe.relief == ReliefEngine::Lem
        && rock_crit.size() == data.height.data().size()) {
        report("desprendimientos");
        RockfallResult fall = rockfall_talus(data.height, rock_crit, repose,
                                             data.hydrology.water_level, cfg.sea_level,
                                             recipe.late_history ? mars_rockfall_params()
                                                                 : RockfallParams{});
        data.rockfall_stats = fall.stats;
        talus_m = std::move(fall.talus_m);
    }
    rock_crit = {};
    repose = {};
    if (recipe.late_history) {
        // La arena se asienta sobre el relieve ya relajado y con su red de
        // desprendimientos: ni la erosión térmica ni los derrubios la tocan.
        report("arena eolica");
        deposit_mars_sand(data, cfg);
    }
    // Sin océano no hay banda litoral: exposición nula en todo el dominio.
    const size_t cells = data.height.data().size();
    CoastExposure coast{std::vector<float>(cells, 0.0f),
                        std::vector<float>(cells, 0.0f),
                        std::vector<std::uint8_t>(cells, 0)};
    if (recipe.has_ocean) {
        report("oleaje");
        coast = compute_coast_exposure(data.height, data.hydrology, cfg);
        // Erosión marina (Sunamura): el oleaje socava la costa expuesta y sin
        // cobertura de playa; la plataforma, el frente vertical y los
        // farallones emergen del retroceso. La exposición se recalcula sobre
        // la costa nueva.
        report("abrasion costera");
        const CliffRetreatStats abrasion =
            erode_rocky_coast(data.height, data.hydrology, coast, data.lithology,
                              data.litho_res, noise, cfg);
        if (abrasion.eroded_cells > 0) {
            coast = compute_coast_exposure(data.height, data.hydrology, cfg);
        }
    }
    // La luz solo depende del relieve final (ya socavado por la abrasión): se
    // hornea ANTES de clasificar porque la ecología usa la radiación (sombra
    // arrojada + AO de cielo).
    report("luz");
    compute_lighting(data, cfg);
    report("clima");
    data.precip_res = std::min(cfg.resolution, 1024);
    const size_t precip_cells =
        static_cast<size_t>(data.precip_res) * static_cast<size_t>(data.precip_res);
    data.precipitation = recipe.has_atmosphere
        ? orographic_precipitation(data.height, cfg.sea_level, data.wind, data.precip_res)
        : std::vector<float>(precip_cells, 0.0f);
    report("materiales");
    if (recipe.has_life) {
        classify_materials(data, noise, coast, talus_m);
        if (recipe.aeolian_sand) {
            classify_erg_materials(data);
        }
    } else {
        classify_barren_materials(data, talus_m, breccia);
        data.dryness.assign(precip_cells, 1.0f);
    }
    data.wave_energy = std::move(coast.wave_energy);
    if (recipe.has_ocean && recipe.has_life) {
        report("dunas costeras");
        raise_foredunes(data);
    }

    return data;
}

} // namespace terrain
