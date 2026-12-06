// Contrato del mundo «luna»: superficie lunar: cráteres de impacto, sin agua ni aire.

#include "terrain/world_recipe.h"

#include <gtest/gtest.h>

TEST(MundoMoon, EsUnRecorteSinOceano) {
    EXPECT_FALSE(terrain::recipe_for(terrain::WorldKind::Moon).has_ocean);
}
