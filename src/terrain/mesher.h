#pragma once

#include "render/mesh.h"
#include "terrain/generator.h"

#include <optional>

namespace terrain {

// Color base por material (low-poly: color plano por triángulo + jitter).
glm::vec3 material_color(Material m);

// Hash determinista → [0,1): variación sutil de tono por vértice.
float hash01(int x, int z);

// Value noise sobre la retícula de hash01: determinista y compartido entre
// niveles de LOD y la paleta (mismo mundo → mismos parches, sin popping).
float value_noise(float x, float z);

// Lámina de agua interior (lagos + ríos). std::nullopt si no hay agua.
// Vértice: color = (n.x, desvío lateral al eje del río, n.z) de la normal
// suave de la lámina, normal = (v.x, calado, v.z), light = (whitewater,
// semiancho de la cinta; 0 = lámina entera).
std::optional<render::Mesh> build_water_mesh(const TerrainData& data);

// Plano del mar, bastante mayor que la isla para que se pierda en la niebla.
// Rejilla de kSeaPlaneRes² quads sobre ±sea_plane_half(isla); el shader del
// remanso reproduce su interpolación para enrasar con las olas de vértice.
// Un faldón de quads une su contorno con un círculo de kSeaHorizonRadiusM
// (el mar llega al horizonte, sin borde cuadrado).
inline constexpr int kSeaPlaneRes = 64;
inline constexpr float kSeaHorizonRadiusM = 200000.0f;
[[nodiscard]] constexpr float sea_plane_half(float island_size_m) {
    return island_size_m * 2.0f;
}
render::Mesh build_sea_plane(float island_size_m, float sea_level);

// LÁMINA DE LAVADO (T3): malla pegada a la playa (heightfield + kShoreSheetLiftM)
// en la banda litoral entre kShoreSheetBelowM bajo el mar y kShoreSheetTopM
// sobre él. El shader del agua pinta en ella la arena mojada y el lavado que
// sube y baja por la playa hasta el remonte de cada ola, cosa que el plano del
// mar (a cota fija) no puede. std::nullopt sin océano.
inline constexpr float kShoreSheetTopM = 2.5f;     // remonte máximo (Hunt, H = 2 m)
inline constexpr float kShoreSheetBelowM = 0.3f;
inline constexpr float kShoreSheetLiftM = 0.03f;
inline constexpr float kShoreSheetMinEnergy = 0.005f;
std::optional<render::Mesh> build_shore_sheet(const TerrainData& data);

// Zócalo de un recorte de tierra firme: pared de roca que baja desde el
// contorno del terreno hasta una base plana bajo el punto más bajo del mundo.
// Sin él, el recorte se ve desde fuera como una lámina sin grosor. std::nullopt
// en los mundos con océano (el mar llega al borde).
std::optional<render::Mesh> build_domain_plinth(const TerrainData& data);

} // namespace terrain
