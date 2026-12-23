#pragma once

// Nieve visible para la siembra: la misma cobertura que Palette::layers()
// manda al fragment del terreno. La nieve cubre celdas que la ecología
// clasifica como pradera, bosque o roca, así que decidir por el material
// dejaba césped y flores sobre un nevero continuo. Sin OpenGL.

#include "render/terrain_shader_constants.h"
#include "terrain/detail.h"
#include "terrain/palette.h"
#include "terrain/value_noise.h"

#include <glm/glm.hpp>

namespace veg {

// El contacto se dibuja en 0.5: la planta se enrarece desde que asoman los
// primeros neveros y falta donde la nieve ya es continua.
inline constexpr float kHerbSnowLo = 0.20f;
inline constexpr float kHerbSnowHi = 0.50f;
// Una conífera adulta sobresale del manto y su copa cónica lo descarga:
// quedan pies sueltos algo por encima del contacto.
inline constexpr float kConiferSnowLo = 0.35f;
inline constexpr float kConiferSnowHi = 0.75f;
inline constexpr float kAdultAge = 0.45f; // [0, 1] sorteo de edad del pie

// Fracción [0, 1] de hierba, flor o mata que queda bajo una cobertura de nieve.
[[nodiscard]] inline float herb_snow_share(float snow) noexcept {
    return 1.0f - glm::smoothstep(kHerbSnowLo, kHerbSnowHi, snow);
}

// Fracción de árboles: la frondosa y el brinzal corren la suerte de la mata.
[[nodiscard]] inline float tree_snow_share(float snow, bool conifer, float age) noexcept {
    return conifer && age >= kAdultAge
               ? 1.0f - glm::smoothstep(kConiferSnowLo, kConiferSnowHi, snow)
               : herb_snow_share(snow);
}

class SnowMask {
public:
    SnowMask(const terrain::TerrainData& data, const terrain::DetailSampler& sampler)
        : sampler_(&sampler), palette_(data),
          facet_m_(kNearFacetCells * data.height.cell_size()) {}

    // Cobertura [0, 1] pintada en un punto, con la faceta más fina del terreno.
    [[nodiscard]] float at(float wx, float wz) const {
        if (!palette_.has_snow()) {
            return 0.0f;
        }
        const glm::vec2 w = warp(wx, wz);
        const float cx = wx + w.x;
        const float cz = wz + w.y;
        return palette_.snow_on(sampler_->material_near(cx, cz),
                                sampler_->normal_at_scale(wx, wz, facet_m_),
                                sampler_->height(wx, wz), cx, cz, facet_m_);
    }

    [[nodiscard]] const terrain::Palette& palette() const { return palette_; }

private:
    static constexpr float kNearFacetCells = 0.5f; // nivel 0 de ChunkedTerrain

    // Serpenteo con el que la malla lee el material (material_warp en
    // faceted_mesh.cpp), con sus mismas constantes compartidas.
    [[nodiscard]] static glm::vec2 warp(float wx, float wz) {
        const float x = wx * PT_MATERIAL_WARP_FREQ;
        const float z = wz * PT_MATERIAL_WARP_FREQ;
        const glm::vec2 n{terrain::value_noise(x + PT_MATERIAL_WARP_X_OFFSET_X,
                                               z + PT_MATERIAL_WARP_X_OFFSET_Z),
                          terrain::value_noise(x + PT_MATERIAL_WARP_Z_OFFSET_X,
                                               z + PT_MATERIAL_WARP_Z_OFFSET_Z)};
        return (n - 0.5f) * 2.0f * PT_MATERIAL_WARP_AMP;
    }

    const terrain::DetailSampler* sampler_;
    terrain::Palette palette_;
    float facet_m_;
};

} // namespace veg
