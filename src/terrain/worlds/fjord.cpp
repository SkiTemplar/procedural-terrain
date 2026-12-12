// Mundo «fiordos»: tramo de costa glaciar. La ventana es un RECORTE: el mar
// abierto queda a un lado y la tierra sigue más allá de los otros tres (margen
// simulado). Una meseta cristalina de poco relieve (superficie paleica) en la
// que los ríos se encajan desde la costa siguiendo las fracturas (LEM), y
// sobre ella varias glaciaciones de un inlandsis que entra por el borde de
// tierra adentro y sale al mar (glacial.h): el hielo grueso de los valles
// talla artesas por debajo del nivel del mar, el delgado y frío de la meseta
// la conserva, y la transgresión postglaciar ahoga las artesas.

#include "terrain/glacial.h"
#include "terrain/lem.h"
#include "terrain/macro_priors.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <execution>
#include <numeric>
#include <vector>

namespace terrain {

namespace {

// Distancia (km) del centro de la ventana a la línea de costa exterior, a
// través del rumbo, y anchura del escarpe con que la meseta cae al mar.
constexpr float kCoastOffsetKm = 2.3f;
constexpr float kEscarpmentKm = 1.5f;
constexpr float kShelfDepthM = 170.0f;
constexpr float kShelfWidthKm = 3.0f;
constexpr int kPreGlacialLemIters = 60;
// Cuenca de tierra adentro (m²) que drenaba hacia esta costa antes del hielo.
// Pequeña: los valles preglaciares nacen cerca del borde interior y suben
// deprisa tierra adentro, así que el hielo solo alcanza espesor para tallar
// bajo el mar en su tramo bajo y el fiordo acaba en una cabecera.
constexpr double kHinterlandAreaM2 = 4.0e6;
// Superficie paleica: meseta de poco relieve que sube suavemente tierra
// adentro; los ríos se encajan en ella desde la costa sin llegar a consumirla.
constexpr float kPlateauHeightM = 880.0f;
constexpr float kPlateauRiseMPerKm = 18.0f;
constexpr float kPlateauReliefM = 230.0f;
// Fracturas del zócalo: las trazas son los ceros de dos campos suaves, así
// que salen sinuosas, se bifurcan y se cortan. Una familia va alargada a
// través de la costa (la que siguen los fiordos troncales) y otra, más débil,
// sin rumbo preferente (brazos y valles colgados). Su intensidad varía a lo
// largo de la traza: unas fracturas son zonas de falla y otras apenas juntas.
constexpr float kTrunkFreqAlongKm = 0.150f;  // a lo largo de la costa
constexpr float kTrunkFreqAcrossKm = 0.045f; // a través
constexpr float kTrunkBand = 0.17f;
constexpr float kBranchFreqKm = 0.190f;
constexpr float kBranchBand = 0.12f;
constexpr float kBranchWeight = 0.60f;
// Surco (m) que la roca triturada de una fractura deja ya en la meseta de
// partida; el resto del valle preglaciar lo encajan los ríos desde la costa.
constexpr float kFractureGrooveM = 120.0f;
// El paisaje actual es postglaciar. Donde hubo hielo, este arrasó el regolito
// y el suelo solo ha tenido desde la deglaciación para formarse; el
// encajamiento fluvial preglaciar que midió el LEM (transitorio y concentrado
// en las fracturas) ya no actúa sobre unas paredes que hoy pierden material
// por gravedad, cosa que la ecología resuelve con la pendiente. La denudación
// va en unidades de levantamiento del LEM (1 = equilibrio).
constexpr float kDeglaciationYr = 11000.0f;
constexpr float kPostglacialDenudation = 0.25f;
constexpr float kGlaciatedIceM = 5.0f;
constexpr float kUnglaciatedAgeYr = 1.0e9f;

float smooth01(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

std::vector<int> row_indices(int res) {
    std::vector<int> rows(static_cast<std::size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    return rows;
}

} // namespace

MacroPriors fjord_priors(const PriorsContext& ctx) {
    const int vres = ctx.macro_res;
    const float cell = ctx.macro_cell;
    const float half = ctx.cfg.size_m * 0.5f;
    const int margin = std::max(
        1, static_cast<int>(std::lround(ctx.margin_frac * static_cast<float>(vres - 1))));
    const int res = vres + 2 * margin;
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);

    MacroPriors out;
    out.res = res;
    out.margin = margin;
    out.uplift.resize(n);
    out.lithology.resize(n);
    out.seabed.resize(n);

    // u a lo largo de la costa, v a través: tierra adentro hacia −v, mar
    // abierto hacia +v. El hielo cruza de −v a +v.
    const glm::vec2 axis = ctx.axis;
    const glm::vec2 perp{-axis.y, axis.x};
    const auto rows = row_indices(res);

    std::vector<float> relief_raw(n);
    std::vector<float> cliff(n);
    LemOptions lem;
    lem.initial_m.resize(n);
    lem.fracture_k.resize(n);
    std::vector<float> trunk(n);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        const float wz = -half + static_cast<float>(z - margin) * cell;
        for (int x = 0; x < res; ++x) {
            const float wx = -half + static_cast<float>(x - margin) * cell;
            const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                                + static_cast<std::size_t>(x);
            const glm::vec3 p_km{wx / 1000.0f, 0.0f, wz / 1000.0f};
            const glm::vec3 pw = ctx.noise.warp(p_km, 1.15f, 0.22f);
            const float u = pw.x * axis.x + pw.z * axis.y;
            const float v = pw.x * perp.x + pw.z * perp.y;

            // Costa exterior sinuosa (cabos y ensenadas de ~3 km).
            const float lobes =
                ctx.noise.fbm(glm::vec3{pw.x * 0.30f + 7.1f, 0.0f, pw.z * 0.30f - 4.3f}, 3);
            const float inland_km = kCoastOffsetKm + 0.9f * lobes - v;

            const float trunk_field = ctx.noise.fbm(
                glm::vec3{u * kTrunkFreqAlongKm + 13.0f, 0.0f, v * kTrunkFreqAcrossKm - 5.0f}, 2);
            const float trunk_strength = smooth01(
                -0.45f, -0.05f, ctx.noise.fbm(p_km * 0.11f + glm::vec3{19.0f, 0.0f, -8.0f}, 2));
            const float branch_field =
                ctx.noise.fbm(p_km * kBranchFreqKm + glm::vec3{-31.0f, 0.0f, 5.0f}, 2);
            const float branch_strength = smooth01(
                -0.10f, 0.30f, ctx.noise.fbm(p_km * 0.14f + glm::vec3{3.0f, 0.0f, 47.0f}, 2));
            trunk[i] = trunk_strength * (1.0f - smooth01(0.0f, kTrunkBand, std::abs(trunk_field)));
            const float fracture = std::max(
                trunk[i],
                kBranchWeight * branch_strength
                    * (1.0f - smooth01(0.0f, kBranchBand, std::abs(branch_field))));

            const float continent = smooth01(-0.30f, 0.30f, inland_km + 0.25f * fracture - 0.12f);
            const float plateau = smooth01(0.0f, kEscarpmentKm, inland_km);

            // Roca cristalina dura (granito/gneis, litología baja) con bandas
            // fracturadas a lo largo de los lineamientos.
            const float base_lith = priors::lithology(ctx.noise, axis, p_km);
            out.lithology[i] = std::clamp(0.10f + 0.25f * base_lith + 0.40f * fracture, 0.05f, 0.80f);

            const float tec = priors::tectonic_relief(ctx.noise, axis, p_km);
            relief_raw[i] = continent * (0.60f + 0.40f * tec) * (1.0f - 0.25f * fracture);

            const float swell =
                ctx.noise.fbm(glm::vec3{pw.x * 0.42f - 3.7f, 0.0f, pw.z * 0.42f + 11.9f}, 4);
            lem.initial_m[i] =
                plateau * (kPlateauHeightM + kPlateauRiseMPerKm * std::clamp(inland_km, 0.0f, 12.0f)
                           + kPlateauReliefM * (swell + 0.6f * (tec - 0.5f)) - kFractureGrooveM * fracture);

            lem.fracture_k[i] = 1.0f + 4.0f * fracture;

            // Plataforma somera (strandflat) que se hunde mar adentro.
            const float shelf = smooth01(0.0f, kShelfWidthKm, -inland_km);
            out.seabed[i] = -kShelfDepthM * shelf;

            // Paredes de fiordo de roca dura: acantilado alto para que
            // shape_coast no aplaste las laderas en playas anchas de arena.
            cliff[i] = std::clamp(0.84f + 0.14f * (1.0f - out.lithology[i]), 0.0f, 1.0f);
        }
    });

    // El campo de acantilado va en el grid visible.
    out.cliff.resize(static_cast<std::size_t>(vres) * static_cast<std::size_t>(vres));
    for (int z = 0; z < vres; ++z) {
        for (int x = 0; x < vres; ++x) {
            out.cliff[static_cast<std::size_t>(z) * vres + x] =
                cliff[static_cast<std::size_t>(z + margin) * res + (x + margin)];
        }
    }

    // Ríos antecedentes: la cuenca de tierra adentro entra por las fracturas
    // troncales del borde interior. Con ese caudal los valles preglaciares
    // llegan a la costa con poca pendiente, y es en esos fondos bajos donde
    // el hielo alcanza espesor para tallar.
    lem.inflow_m2.assign(n, 0.0f);
    {
        std::vector<std::size_t> entry;
        double weight_sum = 0.0;
        for (int z = 0; z < res; ++z) {
            for (int x = 0; x < res; ++x) {
                if (x != 0 && z != 0 && x != res - 1 && z != res - 1) {
                    continue;
                }
                const float nx = x == 0 ? -1.0f : (x == res - 1 ? 1.0f : 0.0f);
                const float nz = z == 0 ? -1.0f : (z == res - 1 ? 1.0f : 0.0f);
                const float facing = (nx * perp.x + nz * perp.y) / std::sqrt(nx * nx + nz * nz);
                const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                                    + static_cast<std::size_t>(x);
                if (facing < -0.35f && trunk[i] > 0.5f) {
                    entry.push_back(i);
                    weight_sum += static_cast<double>(trunk[i]) * trunk[i];
                }
            }
        }
        for (const std::size_t i : entry) {
            lem.inflow_m2[i] = static_cast<float>(kHinterlandAreaM2 * trunk[i] * trunk[i]
                                                  / std::max(weight_sum, 1.0e-6));
        }
    }

    priors::normalize_to_percentile(relief_raw, 0.88f);
    for (std::size_t i = 0; i < n; ++i) {
        out.uplift[i] = relief_raw[i];
    }

    // Fase 1: disección fluvial preglaciar (LEM con batimetría marina).
    // El borde del grid simulado es una pared: los ríos solo desaguan al mar.
    const float uplift_total_m = 0.15f * ctx.cfg.mountain_height_m;
    LemStats lem_stats;
    std::vector<float> bed = run_lem(out.uplift, out.lithology, res, cell, uplift_total_m,
                                     kPreGlacialLemIters, ctx.wind, out.seabed, &lem_stats,
                                     /*closed_border=*/true, lem);

    // Fase 2: varias glaciaciones con ELA descendente (glacial.h). Las lenguas
    // más caudalosas excavan artesas en U por debajo del nivel del mar sin
    // generar lagos-pozo (la sobreexcavación queda acotada por el espesor).
    GlacialParams gp;
    gp.sea_bed_m = ctx.cfg.coast_flood_m;
    gp.ela_m = {820.0f, 580.0f, 380.0f};
    gp.years_per_cycle = 18000.0f;
    gp.erosion_k = 0.35e-4f;
    gp.overdeepening_ratio = 0.55f;
    gp.max_step_erosion_m = 14.0f;
    // Inlandsis que cruza la costa perpendicular al rumbo del macizo.
    gp.inflow_dir_x = perp.x;
    gp.inflow_dir_z = perp.y;
    gp.inflow_m2_yr = 2.0e3f;
    gp.calving_depth_m = 60.0f;
    gp.cold_base_thickness_m = 120.0f;
    gp.warm_base_thickness_m = 420.0f;

    GlacialResult gl = glaciate(bed, res, cell, gp);
    out.surface_age_yr.assign(n, kUnglaciatedAgeYr);
    if (lem_stats.denudation.size() == n) {
        for (std::size_t i = 0; i < n; ++i) {
            if (gl.ice_max[i] >= kGlaciatedIceM) {
                out.surface_age_yr[i] = kDeglaciationYr;
                lem_stats.denudation[i] =
                    std::min(lem_stats.denudation[i], kPostglacialDenudation);
            }
        }
    }
    out.relief = std::move(gl.bed);
    out.relief_stats = std::move(lem_stats);
    return out;
}

} // namespace terrain
