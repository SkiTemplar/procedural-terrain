#pragma once

#include "terrain/biome.h"
#include "veg/models.h"

#include <glm/glm.hpp>

namespace veg {

// Lo que la vegetación necesita de una especie para dibujarla: la malla, su
// lectura lejana en el dosel y cómo la tiñe el clima.
struct SpeciesVisual {
    ModelData model;
    float crown_radius_m = 2.5f;     // radio de copa a escala 1 (dosel lejano)
    glm::vec3 foliage{0.3f, 0.5f, 0.2f}; // color medio de follaje (dosel lejano)
    float scale = 1.0f;              // escala media del individuo
    bool conifer = false;            // matiz de conífera (azulado, oscuro)
    bool deciduous = false;          // vira en otoño en los rodales de poco vigor
    bool living = true;              // follaje vivo: lo tiñen el clima y el rodal
};

// Registro especie → malla. Hoy cada especie es una variante de los árboles
// procedurales de models.cpp (proporciones, colores de tronco y follaje);
// cuando existan los modelos de assets/models/<nombre>, basta con cambiar
// este registro: la ecología y la colocación solo conocen la especie.
[[nodiscard]] SpeciesVisual species_visual(terrain::Species species);

} // namespace veg
