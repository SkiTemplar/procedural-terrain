// Mundo «selva»: llanura tropical: río con meandros, humedal y selva.
// Pendiente de motor propio: de momento hereda los priors de la cordillera.

#include "terrain/macro_priors.h"

namespace terrain {

MacroPriors jungle_priors(const PriorsContext& ctx) {
    return priors::inland(ctx);
}

} // namespace terrain
