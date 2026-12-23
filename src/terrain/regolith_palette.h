#pragma once

#include "terrain/generator.h"

#include <glm/glm.hpp>

#include <cstdint>

// Paleta de los mundos sin vida (WorldRecipe::has_life == false): el color
// del suelo es el albedo que dejó la simulación (composición y madurez del
// regolito, TerrainData::surface_albedo), sin vegetación ni nieve.
namespace terrain {

// Color base de regolito (Sand), pared desnuda (Rock) o canchal (Gravel) a la
// cota `y`. Con serie estratificada la pared toma el color de la capa que
// aflora y el canchal lo mezcla con el del regolito (deriva de la pared).
[[nodiscard]] glm::vec3 barren_ground(const TerrainData& data, Material m, float wx, float wz,
                                      float y);

// Parte de ese color que sale de la serie estratificada (0 sin estratos).
[[nodiscard]] float barren_strata_share(const TerrainData& data, Material m);

// Variación por faceta: solo el pequeño salto de valor entre caras vecinas
// (el regolito no tiene pátinas ni líquenes que dependan de la orientación).
[[nodiscard]] glm::vec3 barren_face(glm::vec3 base, std::uint32_t id);

} // namespace terrain
