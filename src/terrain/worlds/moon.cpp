// Mundo «luna»: superficie lunar: cráteres de impacto, sin agua ni aire.
// Pendiente de motor propio: de momento hereda los priors de la cordillera.

#include "terrain/macro_priors.h"

namespace terrain {

MacroPriors moon_priors(const PriorsContext& ctx) {
    return priors::inland(ctx);
}

} // namespace terrain
