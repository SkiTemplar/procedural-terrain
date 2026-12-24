#pragma once

#include "terrain/biome.h"
#include "veg/models.h"

#include <glm/glm.hpp>

#include <vector>

namespace veg {

// Color medio de hoja de assets/models/shrub_sage.glb. El tinte de clima seco se
// calcula sobre él: si no es el de la malla, la mata sale de otro color.
inline constexpr glm::vec3 kSageFoliage{0.270f, 0.374f, 0.215f};

// Niveles de detalle de una malla: [0] el de máximo detalle, siempre presente;
// los siguientes, más simples, solo si el kit los trae.
using ModelLods = std::vector<ModelData>;

// Lo que la vegetación necesita de una especie para dibujarla: sus variantes
// de malla (3 del kit de Blender en assets/models si existen, o el modelo
// procedural de respaldo), su lectura lejana en el dosel y cómo la tiñe el clima.
struct SpeciesVisual {
    std::vector<ModelLods> variants;
    float crown_radius_m = 2.5f;     // radio de copa a escala 1 (dosel lejano)
    glm::vec3 foliage{0.3f, 0.5f, 0.2f}; // color medio de follaje (dosel lejano)
    float scale = 1.0f;              // escala media del individuo
    float height_m = 1.0f;           // altura del modelo a escala 1
    bool conifer = false;            // matiz de conífera (azulado, oscuro)
    bool deciduous = false;          // vira en otoño en los rodales de poco vigor
    bool living = true;              // follaje vivo: lo tiñen el clima y el rodal
};

// Registro especie → mallas. Carga las variantes del kit de Blender en
// assets/models/<especie>.glb cuando existe y cae al modelo procedural si falta.
[[nodiscard]] SpeciesVisual species_visual(terrain::Species species);

} // namespace veg
