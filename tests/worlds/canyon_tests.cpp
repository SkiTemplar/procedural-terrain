// Contrato del mundo «canon»: cañón, mesas y badlands: estratos horizontales y río exógeno.

#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

TEST(MundoCanyon, EsUnRecorteSinOceano) {
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Canyon).has_ocean);
}
