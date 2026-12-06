#pragma once

#include "terrain/generator.h"

#include <string>

namespace terrain {

// Exporta el mundo generado a los ficheros que importa el Landscape de Unreal
// Engine: mapa de alturas de 16 bits (`height.r16`) y una máscara de 8 bits
// por capa de material (`layer_<nombre>.r8`), todos cuadrados de
// kUnrealLandscapeSize muestras, más `LEEME.txt` con las escalas de
// importación. Devuelve false (y describe el fallo en `error`) si no puede
// escribir algún fichero.
inline constexpr int kUnrealLandscapeSize = 4033; // tamaño válido de Landscape (63×63 quads, 64 componentes)

[[nodiscard]] bool export_unreal(const TerrainData& data, const std::string& dir,
                                 std::string& error);

} // namespace terrain
