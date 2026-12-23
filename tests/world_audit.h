#pragma once

// Auditoría de errores de generación sobre un mundo ya generado: cada defecto
// se cuenta y guarda su peor caso, con la posición para poder ir a verlo. Sin
// OpenGL. La usan las pruebas y el repaso de los mundos a tamaño de juego.

#include "terrain/generator.h"

#include <string>
#include <vector>

namespace audit {

struct Defect {
    std::string name;
    std::size_t cells = 0;
    float worst = 0.0f; // en la unidad del defecto (m salvo que se diga)
    float x_m = 0.0f;
    float z_m = 0.0f;
};

struct Report {
    std::size_t river_cells = 0;
    std::size_t axis_cells = 0;
    std::vector<Defect> defects;

    [[nodiscard]] const Defect& at(const std::string& name) const;
};

[[nodiscard]] Report run(const terrain::TerrainData& data);
// Vuelca cota, lámina y caudal alrededor de un punto (m).
// Imprime `count` tomas para --shots repartidas por los ríos (de arroyo a río
// grande): cámara unos metros aguas arriba del eje, mirando aguas abajo.
void views(const terrain::TerrainData& data, int count);

void dump(const terrain::TerrainData& data, float x_m, float z_m, int radius);
void print(const std::string& world, const Report& report);

} // namespace audit
