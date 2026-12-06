// Contrato del mundo «volcan»: edificio volcánico: cono, coladas y caldera.

#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

TEST(MundoVolcano, EsUnRecorteSinOceano) {
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Volcano).has_ocean);
}
