// Mundo «volcan»: edificio volcánico: cono, coladas y caldera.
// Pendiente de motor propio: de momento hereda los priors de la cordillera.

#include "terrain/macro_priors.h"

namespace terrain {

MacroPriors volcano_priors(const PriorsContext& ctx) {
    return priors::inland(ctx);
}

} // namespace terrain
