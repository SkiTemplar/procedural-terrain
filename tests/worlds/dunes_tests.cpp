// Contrato del mundo «dunas»: mar de arena: dunas por transporte eólico.

#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

TEST(MundoDunes, EsUnRecorteSinOceano) {
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Dunes).has_ocean);
}
