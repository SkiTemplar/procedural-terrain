// Mundo «dunas»: mar de arena: dunas por transporte eólico.
// Pendiente de motor propio: de momento hereda los priors de la cordillera.

#include "terrain/macro_priors.h"

namespace terrain {

MacroPriors dunes_priors(const PriorsContext& ctx) {
    return priors::inland(ctx);
}

} // namespace terrain
