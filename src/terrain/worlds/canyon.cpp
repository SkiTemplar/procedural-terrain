// Mundo «canon»: cañón, mesas y badlands: estratos horizontales y río exógeno.
// Pendiente de motor propio: de momento hereda los priors de la cordillera.

#include "terrain/macro_priors.h"

namespace terrain {

MacroPriors canyon_priors(const PriorsContext& ctx) {
    return priors::inland(ctx);
}

} // namespace terrain
