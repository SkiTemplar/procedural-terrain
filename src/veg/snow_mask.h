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

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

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
          facet_m_(kNearFacetCells * data.height.cell_size()),
          half_m_(0.5f * data.height.size()),
          tile_m_(kTileCells * data.height.cell_size()),
          tiles_((data.height.resolution() + kTileCells - 1) / kTileCells) {
        if (palette_.has_snow()) {
            mark_snowy_tiles(data);
        }
    }

    // Cobertura [0, 1] pintada en un punto, con la faceta más fina del terreno.
    [[nodiscard]] float at(float wx, float wz) const {
        if (!palette_.has_snow() || !maybe_snow_[tile_index(tile_of(wx), tile_of(wz))]) {
            return 0.0f;
        }
        return painted(wx, wz);
    }

    // La misma cobertura sin el descarte por teselas.
    [[nodiscard]] float painted(float wx, float wz) const {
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

    // Descarte por teselas de ~80 m: la consulta exacta lee unas 60 muestras y
    // el césped la hace en cada celda al moverse la cámara. El margen de cota
    // cubre el relieve fino y la tesela vecina, el alcance del núcleo de nieve.
    static constexpr int kTileCells = 32;
    static constexpr float kDetailMarginM = 5.0f;

    [[nodiscard]] int tile_of(float w) const {
        return std::clamp(static_cast<int>((w + half_m_) / tile_m_), 0, tiles_ - 1);
    }
    [[nodiscard]] std::size_t tile_index(int tx, int tz) const {
        return static_cast<std::size_t>(tz) * static_cast<std::size_t>(tiles_)
             + static_cast<std::size_t>(tx);
    }

    void mark_snowy_tiles(const terrain::TerrainData& data) {
        maybe_snow_.assign(tile_index(0, tiles_), 0);
        const int res = data.height.resolution();
        const float floor_y = palette_.snow_floor() - kDetailMarginM;
        std::size_t i = 0;
        for (int z = 0; z < res; ++z) {
            for (int x = 0; x < res; ++x, ++i) {
                if (data.material[i] == terrain::Material::Snow || data.height.at(x, z) > floor_y) {
                    mark_around(x / kTileCells, z / kTileCells);
                    // El resto de la fila de esta tesela no añade nada.
                    const int skip = std::min((x / kTileCells + 1) * kTileCells, res) - 1 - x;
                    x += skip;
                    i += static_cast<std::size_t>(skip);
                }
            }
        }
    }

    void mark_around(int tx, int tz) {
        for (int z = std::max(tz - 1, 0); z <= std::min(tz + 1, tiles_ - 1); ++z) {
            for (int x = std::max(tx - 1, 0); x <= std::min(tx + 1, tiles_ - 1); ++x) {
                maybe_snow_[tile_index(x, z)] = 1;
            }
        }
    }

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
    float half_m_;
    float tile_m_;
    int tiles_;
    std::vector<std::uint8_t> maybe_snow_;
};

} // namespace veg
