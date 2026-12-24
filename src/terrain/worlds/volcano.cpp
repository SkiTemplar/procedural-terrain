// Mundo «volcan»: recorte de 10×10 km dominado por un estratovolcán. El
// edificio no sale del LEM de estado estacionario sino de su historia
// eruptiva simulada (terrain/volcano_history.h), que ya trae su erosión.

#include "terrain/macro_priors.h"
#include "terrain/volcano_history.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace terrain {

namespace {

// Producción máxima de suelo (Heimsath), que la ecología expresa como 2 en
// las unidades relativas de la denudación del LEM: la denudación del
// edificio (m/año) se pasa a esas unidades. La ceniza y la escoria, porosas
// y vítreas, se meteorizan deprisa (andosoles): ~0.5 mm/año frente al ~0.1
// de una roca cristalina.
constexpr float kSoilProductionMPerYr = 5.0e-4f;
constexpr float kSoilProductionRelative = 2.0f;

// Volcán en reposo con erupciones recientes: el gas del conducto calienta el
// suelo del cráter. 100 W/m² funden ~26 mm/día de agua, lo que un factor
// grado-día de 5 mm/(°C·día) consigue con ~5 °C de aire.
constexpr float kVentFluxWm2 = 80.0f;      // media junto a la boca
constexpr float kMeltCPerWm2 = 0.052f;
constexpr float kVentHeatRadiusM = 300.0f; // el gas sale por el fondo y la pared baja
// El gas sale por fracturas: hay suelo que humea junto a suelo frío.
constexpr float kFractureContrast = 0.9f;
constexpr float kFracturePerKm = 9.0f;

std::vector<float> vent_heat(const PriorsContext& ctx, const VolcanoBuild& b, int margin) {
    const volcanic::Edifice& ed = b.edifice;
    const float origin = -0.5f * ctx.cfg.size_m - static_cast<float>(margin) * ctx.macro_cell;
    std::vector<float> heat(ed.ground.size(), 0.0f);
    for (int z = 0; z < ed.res; ++z) {
        for (int x = 0; x < ed.res; ++x) {
            const glm::vec2 p{origin + static_cast<float>(x) * ed.cell_m,
                              origin + static_cast<float>(z) * ed.cell_m};
            const float r = glm::length(p - b.summit_vent_m) / kVentHeatRadiusM;
            if (r > 3.0f) {
                continue;
            }
            const float leak = 1.0f + kFractureContrast
                * ctx.noise.fbm({p.x * 0.001f * kFracturePerKm, 4.2f,
                                 p.y * 0.001f * kFracturePerKm}, 3);
            heat[ed.idx(x, z)] =
                kVentFluxWm2 * kMeltCPerWm2 * std::exp(-r * r) * std::max(leak, 0.0f);
        }
    }
    return heat;
}

} // namespace

MacroPriors volcano_priors(const PriorsContext& ctx) {
    VolcanoBuild b = build_volcano(ctx);
    volcanic::Edifice& ed = b.edifice;
    MacroPriors p;
    p.res = ed.res;
    p.margin = (ed.res - ctx.macro_res) / 2;
    p.cliff.assign(static_cast<std::size_t>(ctx.macro_res) * ctx.macro_res, 0.0f);
    p.surface_age_yr.resize(ed.ground.size());
    for (std::size_t i = 0; i < ed.ground.size(); ++i) {
        p.surface_age_yr[i] = std::max(b.present_yr - ed.born_yr[i], 0.0f);
    }
    p.relief_stats.alluvium_m = std::move(b.erosion.alluvium_m);
    p.relief_stats.denudation.resize(ed.ground.size(), 0.0f);
    for (std::size_t i = 0; i < b.erosion.rate_m_yr.size(); ++i) {
        p.relief_stats.denudation[i] =
            kSoilProductionRelative * b.erosion.rate_m_yr[i] / kSoilProductionMPerYr;
    }
    p.ground_heat_c = vent_heat(ctx, b, p.margin);
    p.lithology = std::move(ed.lithology);
    p.relief = std::move(ed.ground);
    return p;
}

} // namespace terrain
