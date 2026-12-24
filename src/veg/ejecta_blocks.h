#pragma once

#include "terrain/detail.h"
#include "terrain/generator.h"

#include <glm/glm.hpp>

#include <vector>

// Bloques sueltos de los mundos áridos sin vida: los arrancan los impactos y la
// gravedad, y el viento los deja al descubierto. Sin OpenGL: función pura del
// mundo generado y de su seed.
namespace veg {

struct BlockSite {
    glm::vec3 position{0.0f};
    float scale = 1.0f;
    float yaw = 0.0f;
    float value = 1.0f; // variación individual de luminosidad (tinte)
};

// Vacío en los mundos con vida o sin atmósfera (en la Luna el campo de bloques
// lo resuelven los propios cráteres). La brecha de un cráter reciente lleva
// muchos más que la llanura.
[[nodiscard]] std::vector<BlockSite> ejecta_blocks(const terrain::TerrainData& data,
                                                   const terrain::DetailSampler& sampler);

} // namespace veg
