#pragma once

#include "render/frustum.h"
#include "render/multi_draw.h"
#include "terrain/detail.h"
#include "terrain/generator.h"
#include "veg/veg_lod.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <array>
#include <utility>
#include <vector>

namespace veg {

class CanopyAccumulator;

// Puebla la isla con pinos, frondosos y rocas (instanciados) y los dibuja
// recortados por celdas de 512 m y teselas de 64 m (frustum, distancia y,
// en sombras, tramo de receptores de la cascada), con LOD por tesela y un
// glMultiDrawElementsIndirect por pase. La colocación es determinista por seed y
// usa el DetailSampler: cada árbol pisa exactamente el suelo visible.
class VegRenderer {
public:
    VegRenderer(const terrain::TerrainData& data, const terrain::DetailSampler& sampler);
    ~VegRenderer();

    VegRenderer(const VegRenderer&) = delete;
    VegRenderer& operator=(const VegRenderer&) = delete;

    // Dosel lejano (veg/canopy_layer): rgb = follaje medio, a = cobertura de
    // copa, en una textura del dominio que el terreno lee más allá de la
    // distancia de dibujo de los árboles.
    void bind_canopy(int unit) const;

    // El shader (kVegVert + kVegFrag) debe estar activo con sus uniforms.
    // Dibuja las celdas a menos de max_distance cuyo AABB corta el frustum de
    // la cámara, cada una con el LOD de su distancia.
    void draw(const render::Frustum& view, const glm::vec3& camera_pos,
              float max_distance) const;

    // Pase de sombra: las teselas a la distancia de draw() que corta `light`,
    // el volumen ortográfico de una cascada del sol (normalmente con
    // Frustum::with_shadow_receivers, para descartar lo que no sombrea nada
    // visible), con kShadowVegVert activo y el mismo LOD que en pantalla más
    // `lod_bias` niveles. Sin `understory`, solo árboles y rocas: la sombra de
    // una mata o una liana mide menos que un texel de las cascadas lejanas.
    void draw_casters(const render::Frustum& light, const glm::vec3& camera_pos,
                      float max_distance, int lod_bias = 0, bool understory = true) const;

    size_t total_instances() const { return total_instances_; }

    // Desvanecido del sotobosque (PT_GLSL_UNDERSTORY_FADE, distancia 3D a la
    // cámara): bajo dosel cerrado (>= kClosedCanopyCover capas de copa) entre
    // closed_start y closed_end; en cualquier sitio entre far_start y far_end,
    // donde una mata ya baja del píxel y solo aporta centelleo.
    // Las teselas en que ya se ha desvanecido entero no se dibujan.
    struct UnderstoryFade {
        float closed_start = 150.0f;
        float closed_end = 250.0f;
        float far_start = 380.0f;
        float far_end = 640.0f;
    };
    static constexpr UnderstoryFade kUnderstoryFade{};
    static constexpr float kClosedCanopyCover = 1.2f;
    // Primera instancia del sotobosque en el buffer (u_understory_first).
    GLuint understory_first() const { return understory_first_; }

    // Recorte por oclusión del pase principal (nullptr = sin recorte). Las
    // sombras no se recortan: se dibujan antes que el fotograma y no tienen
    // segunda pasada que corrija la predicción.
    void set_occlusion(render::OcclusionCuller* culler) { occlusion_ = culler; }

    // Trabajo enviado desde el último reset_stats() (--bench): lotes y
    // triángulos del pase principal y de las sombras. No depende de lo que
    // tarde la GPU, así que sirve aunque otra aplicación la esté usando.
    struct DrawStats {
        size_t draws = 0;
        size_t triangles = 0;
        size_t near_triangles = 0; // de ellos, matas y sotobosque
    };
    void reset_stats() const { main_stats_ = {}; shadow_stats_ = {}; }
    const DrawStats& main_stats() const { return main_stats_; }
    const DrawStats& shadow_stats() const { return shadow_stats_; }

    // Censo por tipo (auditoría Fase B): verificable desde el panel ImGui sin
    // volar el mapa contando árboles. Las rocas están a 0 POR DECISIÓN
    // (feedback 2026-07-08 "quitar los peñascos") — el contador lo hace visible.
    struct TypeCounts {
        size_t pines = 0;
        size_t broadleafs = 0;
        size_t rocks = 0;
        size_t tufts = 0;
        size_t bushes = 0;
        size_t logs = 0;
    };
    const TypeCounts& counts() const { return counts_; }

private:
    // Lote de una malla en una celda, con sus instancias ordenadas por tesela
    // (veg_lod.h): tile_start[t] es el offset de la tesela Morton t.
    struct Batch {
        int mesh = 0;              // id en buffers_
        GLuint first_instance = 0; // en el buffer de instancias común
        std::array<unsigned, kTilesPerCell + 1> tile_start{};
    };
    struct Cell {
        glm::vec2 center{0.0f};
        glm::vec3 aabb_min{1e9f}; // envolvente de todas las instancias
        glm::vec3 aabb_max{-1e9f};
        // Envolvente por tesela (vacía: min > max), común a todos los lotes.
        std::array<glm::vec3, kTilesPerCell> tile_min;
        std::array<glm::vec3, kTilesPerCell> tile_max;
        // Cobertura mínima de copa de cada tesela (capas de copa por texel).
        std::array<float, kTilesPerCell> tile_min_cover{};
        // Suelo más bajo que puede recibir la sombra de cada tesela (y el de
        // la celda): recorte de lanzadores por cascada.
        std::array<float, kTilesPerCell> tile_floor{};
        float floor_y = 1.0e9f;
        std::vector<Batch> batches_far;  // árboles y rocas
        std::vector<Batch> batches_near; // matas y arbustos
        Cell() {
            tile_min.fill(glm::vec3{1e9f});
            tile_max.fill(glm::vec3{-1e9f});
        }
    };

    void upload_canopy(const std::vector<glm::vec4>& texels, int resolution);
    enum class Pass { Color, Shadow };
    void draw_cells(const render::Frustum& volume, Pass pass, const glm::vec3& camera_pos, float max_distance, int lod_bias,
                    bool understory, DrawStats& stats) const;
    void emit_batches(const Cell& cell, const std::vector<Batch>& batches,
                      const std::array<int, kTilesPerCell>& lods, bool occludable,
                      bool positions_only, size_t& triangles) const;

    mutable DrawStats main_stats_;
    mutable DrawStats shadow_stats_;

    std::vector<Cell> cells_;
    render::MultiDrawBuffers buffers_;
    mutable std::vector<render::DrawElementsCommand> commands_; // reutilizado
    mutable std::vector<glm::vec4> boxes_;  // caja de cada comando (2 vec4)
    render::OcclusionCuller* occlusion_ = nullptr;
    mutable std::vector<std::pair<float, std::size_t>> order_;   // celdas por distancia
    GLuint canopy_texture_ = 0;
    GLuint understory_first_ = 0; // primera instancia de matas y sotobosque
    size_t total_instances_ = 0;
    TypeCounts counts_;
};

} // namespace veg
