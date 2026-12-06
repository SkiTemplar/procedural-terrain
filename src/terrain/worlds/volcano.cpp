// Mundo «volcan»: recorte de 10×10 km dominado por un estratovolcán. El
// edificio no sale del LEM de estado estacionario sino de su historia
// eruptiva simulada (terrain/volcano_history.h), que ya trae su erosión.

#include "terrain/macro_priors.h"
#include "terrain/volcano_history.h"

#include <algorithm>

namespace terrain {

namespace {

// Producción máxima de suelo (Heimsath), que la ecología expresa como 2 en
// las unidades relativas de la denudación del LEM: la denudación del
// edificio (m/año) se pasa a esas unidades. La ceniza y la escoria, porosas
// y vítreas, se meteorizan deprisa (andosoles): ~0.5 mm/año frente al ~0.1
// de una roca cristalina.
constexpr float kSoilProductionMPerYr = 5.0e-4f;
constexpr float kSoilProductionRelative = 2.0f;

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
    p.lithology = std::move(ed.lithology);
    p.relief = std::move(ed.ground);
    return p;
}

} // namespace terrain
