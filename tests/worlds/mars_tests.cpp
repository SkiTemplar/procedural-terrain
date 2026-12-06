// Contrato del mundo «marte»: Marte: cráteres degradados, cañones y dunas.

#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

TEST(MundoMars, EsUnRecorteSinOceano) {
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Mars).has_ocean);
}
