// Contrato del mundo «selva»: llanura tropical: río con meandros, humedal y selva.

#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

TEST(MundoJungle, EsUnRecorteSinOceano) {
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Jungle).has_ocean);
}
