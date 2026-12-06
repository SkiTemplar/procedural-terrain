// Mundo «fiordos»: costa glaciar: valles en U inundados por el mar.
// Pendiente de motor propio: de momento hereda los priors de la cordillera.

#include "terrain/macro_priors.h"

namespace terrain {

MacroPriors fjord_priors(const PriorsContext& ctx) {
    return priors::inland(ctx);
}

} // namespace terrain
