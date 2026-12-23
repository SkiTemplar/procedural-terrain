#pragma once

#include "render/terrain_shader_constants.h"
#include "terrain/value_noise.h"

#include <glm/glm.hpp>

namespace terrain {

// Domain warp del muestreo de material (feedback 2026-07-08 "colores en
// cuadrado"): desplaza la posición donde se lee el material unos metros según
// un ruido suave → los bordes hierba↔roca↔arena SERPENTEAN en vez de seguir la
// rejilla de celdas. Solo afecta al COLOR; la altura usa la posición real.
// Las constantes viven en render/terrain_shader_constants.h: el fragment del
// terreno replica este warp (mismo ruido) para la textura de detalle, y la
// siembra lo usa para leer la misma nieve que se pinta.
[[nodiscard]] inline glm::vec2 material_warp(float wx, float wz) {
    const float k = PT_MATERIAL_WARP_AMP;
    const float f = PT_MATERIAL_WARP_FREQ;
    const float nx = value_noise(wx * f + PT_MATERIAL_WARP_X_OFFSET_X,
                                 wz * f + PT_MATERIAL_WARP_X_OFFSET_Z) - 0.5f;
    const float nz = value_noise(wx * f + PT_MATERIAL_WARP_Z_OFFSET_X,
                                 wz * f + PT_MATERIAL_WARP_Z_OFFSET_Z) - 0.5f;
    return {nx * 2.0f * k, nz * 2.0f * k};
}

} // namespace terrain
