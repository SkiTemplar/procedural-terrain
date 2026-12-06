// Mundo «fiordos»: costa glaciar — macizo cristalino diseccionado primero por
// ríos (LEM) y tallado después por varias glaciaciones (glacial.h, cierre de
// flujo por ley de Glen + deslizamiento de Budd con plasticidad del hielo).
// La sobreexcavación de las lenguas troncales, sumada a la subida postglaciar
// del nivel del mar, ahoga las artesas en U y deja valles colgados en las
// paredes.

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

constexpr float kMassifRadiusFrac = 0.43f;
constexpr float kShelfDepthM = 260.0f;
constexpr int kPreGlacialLemIters = 110;
// Las lenguas glaciares y los ríos previos aprovechan las fracturas
// transversales al eje del macizo (tectónica de los fiordos noruegos).
constexpr float kLineamentSpacingKm = 2.6f;
constexpr float kLineamentHalfWidthKm = 0.42f;
// Relieve mínimo del borde de la plataforma para que el hielo y el mar no
// queden atrapados en un muro exterior.
constexpr float kBorderFadeLo = 0.84f;
constexpr float kBorderFadeHi = 0.98f;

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
    const int res = ctx.macro_res;
    const float cell = ctx.macro_cell;
    const float size = ctx.cfg.size_m;
    const float half = size * 0.5f;
    const float radius_km = kMassifRadiusFrac * size / 1000.0f;
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);

    MacroPriors out;
    out.res = res;
    out.margin = 0;
    out.uplift.resize(n);
    out.lithology.resize(n);
    out.seabed.resize(n);
    out.cliff.resize(n);

    const glm::vec2 axis = ctx.axis;
    const glm::vec2 perp{-axis.y, axis.x};
    const auto rows = row_indices(res);

    std::vector<float> relief_raw(n);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        const float wz = -half + static_cast<float>(z) * cell;
        for (int x = 0; x < res; ++x) {
            const float wx = -half + static_cast<float>(x) * cell;
            const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                                + static_cast<std::size_t>(x);
            const glm::vec3 p_km{wx / 1000.0f, 0.0f, wz / 1000.0f};
            const glm::vec3 pw = ctx.noise.warp(p_km, 1.15f, 0.22f);

            // Coordenadas a lo largo del eje del macizo (u) y transversales (v).
            const float u = pw.x * axis.x + pw.z * axis.y;
            const float v = pw.x * perp.x + pw.z * perp.y;
            // Macizo alargado (relación 1.35:1) con entrantes litorales en las
            // bandas de fractura transversales: ahí se encajan los ríos previos
            // y, tras ellos, las lenguas glaciares que abrirán los fiordos.
            const float r_ell = std::sqrt((u / 1.18f) * (u / 1.18f) + (v / 0.86f) * (v / 0.86f));
            const float lobes =
                0.22f * ctx.noise.fbm(glm::vec3{pw.x * 0.35f + 7.1f, 0.0f, pw.z * 0.35f - 4.3f}, 3);
            const float r_norm = r_ell / std::max(radius_km, 1.0f) + lobes;

            // Zonas de fractura transversales al eje: roca ligeramente menos
            // resistente y leve depresión en el levantamiento que guía los
            // valles preglaciares hacia la costa.
            const float frac_coord = u + 0.35f * ctx.noise.fbm(p_km * 0.3f + glm::vec3{19.0f, 0.0f, -8.0f}, 2);
            const float mod_u = std::fmod(std::abs(frac_coord), kLineamentSpacingKm);
            const float dist_line = std::min(mod_u, kLineamentSpacingKm - mod_u);
            const float fracture = 1.0f - smooth01(0.0f, kLineamentHalfWidthKm, dist_line);

            const float edge_cheb = std::max(std::abs(wx), std::abs(wz)) / std::max(half, 1.0f);
            const float border_keep = 1.0f - smooth01(kBorderFadeLo, kBorderFadeHi, edge_cheb);

            const float continent =
                (1.0f - smooth01(0.62f, 1.12f, r_norm + 0.14f * fracture)) * border_keep;

            // Roca cristalina dura (granito/gneis, litología baja) con bandas
            // fracturadas a lo largo de los lineamientos.
            const float base_lith = priors::lithology(ctx.noise, axis, p_km);
            out.lithology[i] = std::clamp(0.10f + 0.25f * base_lith + 0.38f * fracture, 0.05f, 0.78f);

            // Meseta/macizo cristalino elevado con crestas tectónicas; baja
            // rápido hacia el mar pero conserva paredes escarpadas.
            const float tec = priors::tectonic_relief(ctx.noise, axis, p_km);
            relief_raw[i] = continent * (0.55f + 0.45f * tec) * (1.0f - 0.32f * fracture);

            // Plataforma submarina: hunde el perímetro a -kShelfDepthM para que
            // las lenguas glaciares y la batimetría salgan sin tapón.
            const float shelf = smooth01(0.0f, 0.55f, 1.0f - continent);
            out.seabed[i] = -kShelfDepthM * shelf * shelf;

            // Paredes de fiordo de roca dura: acantilado alto para que
            // shape_coast no aplaste las laderas en playas anchas de arena.
            out.cliff[i] = std::clamp(0.84f + 0.14f * (1.0f - out.lithology[i]), 0.0f, 1.0f);
        }
    });

    priors::normalize_to_percentile(relief_raw, 0.88f);
    for (std::size_t i = 0; i < n; ++i) {
        out.uplift[i] = relief_raw[i];
    }

    // Fase 1: disección fluvial preglaciar (LEM con batimetría marina).
    const float uplift_total_m = 2.0f * ctx.cfg.mountain_height_m;
    LemStats lem_stats;
    std::vector<float> bed = run_lem(out.uplift, out.lithology, res, cell, uplift_total_m,
                                     kPreGlacialLemIters, ctx.wind, out.seabed, &lem_stats,
                                     /*closed_border=*/false);

    // Fase 2: varias glaciaciones con ELA descendente (glacial.h). Las lenguas
    // más caudalosas excavan artesas en U por debajo del nivel del mar sin
    // generar lagos-pozo (la sobreexcavación queda acotada por el espesor).
    GlacialParams gp;
    gp.sea_bed_m = ctx.cfg.coast_flood_m;
    gp.ela_m = {820.0f, 580.0f, 380.0f};
    gp.years_per_cycle = 18000.0f;
    gp.erosion_k = 1.6e-4f;
    gp.overdeepening_ratio = 0.55f;
    gp.max_step_erosion_m = 14.0f;
    gp.min_channel_flux = 1.5e5f;

    GlacialResult gl = glaciate(bed, res, cell, gp);
    out.relief = std::move(gl.bed);
    out.relief_stats = std::move(lem_stats);
    return out;
}

} // namespace terrain
