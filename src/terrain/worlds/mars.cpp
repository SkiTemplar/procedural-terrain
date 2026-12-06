// Mundo «marte»: Marte: cráteres degradados, cañones y dunas.
// Pendiente de motor propio: de momento hereda los priors de la cordillera.

#include "terrain/macro_priors.h"

namespace terrain {

MacroPriors mars_priors(const PriorsContext& ctx) {
    return priors::inland(ctx);
}

} // namespace terrain
