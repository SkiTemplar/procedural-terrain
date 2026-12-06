// Contrato del mundo «fiordos»: costa glaciar: valles en U inundados por el mar.

#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

TEST(MundoFjord, EsUnRecorteSinOceano) {
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Fjord).has_ocean);
}
