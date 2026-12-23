#pragma once

#include "terrain/generator.h"

#include <vector>

namespace terrain {

// Bruma de irradiación: de noche el suelo húmedo y el agua cargan de vapor el
// aire en contacto con ellos, ese aire se enfría, pesa más y escurre hasta el
// fondo de los valles, donde condensa. El campo describe dónde se acumula; el
// render integra su densidad a lo largo de cada rayo.
struct ValleyFogField {
    int res = 0;
    // Cota (m) del fondo donde se remansa el aire frío: mínimo del relieve en
    // un radio de drenaje, suavizado. En el mar, el nivel del mar.
    std::vector<float> floor_m;
    // Densidad relativa [0,1]: humedad que aportan el suelo y el agua cercana.
    std::vector<float> amount;
};

inline constexpr int kValleyFogRes = 512;

// Campo de `res`² muestras alineado con el dominio (esquina a esquina). Vacío
// (res = 0) en los mundos sin agua o sin atmósfera.
[[nodiscard]] ValleyFogField compute_valley_fog(const TerrainData& data,
                                                int res = kValleyFogRes);

} // namespace terrain
