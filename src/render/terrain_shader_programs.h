#pragma once

#include "render/post_shaders.h"
#include "render/terrain_shaders.h"

#include <array>

namespace render {

struct TerrainShaderProgram {
    const char* name;
    const char* vertex;
    const char* fragment;
};

inline constexpr std::array kTerrainShaderPrograms{
    TerrainShaderProgram{"terrain", kTerrainVert, kTerrainFrag},
    TerrainShaderProgram{"vegetacion", kVegVert, kVegFrag},
    TerrainShaderProgram{"profundidad_terreno", kDepthTerrainVert, kShadowFrag},
    TerrainShaderProgram{"sombra_terreno", kShadowTerrainVert, kShadowFrag},
    TerrainShaderProgram{"sombra_vegetacion", kShadowVegVert, kShadowFrag},
    TerrainShaderProgram{"cesped", kGrassVert, kGrassFrag},
    TerrainShaderProgram{"agua", kWaterVert, kWaterFrag},
    TerrainShaderProgram{"cielo", kSkyVert, kSkyFrag},
    TerrainShaderProgram{"acabado_resolver", kPostVert, kResolveFrag},
    TerrainShaderProgram{"acabado_reducir", kPostVert, kBloomDownFrag},
    TerrainShaderProgram{"acabado_ampliar", kPostVert, kBloomUpFrag},
    TerrainShaderProgram{"acabado_final", kPostVert, kFinalFrag},
    TerrainShaderProgram{"acabado_profundidad", kPostVert, kHalfDepthFrag},
    TerrainShaderProgram{"acabado_bruma", kPostVert, kValleyFogFrag},
    TerrainShaderProgram{"acabado_oclusion", kPostVert, kScreenAoFrag},
    TerrainShaderProgram{"acabado_filtro", kPostVert, kHalfBlurFrag},
};

} // namespace render
