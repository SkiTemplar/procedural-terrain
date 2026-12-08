#pragma once

#include "render/frustum.h"
#include "render/multi_draw.h"
#include "terrain/detail.h"
#include "terrain/generator.h"
#include "veg/veg_lod.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <array>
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

    // El shader (kVegVert + kTerrainFrag) debe estar activo con sus uniforms.
    // Dibuja las celdas a menos de max_distance cuyo AABB corta el frustum de
    // la cámara, cada una con el LOD de su distancia.
    void draw(const render::Frustum& view, const glm::vec3& camera_pos,
              float max_distance) const;

    // Receptores de una cascada: el tramo del frustum de la cámara que la
    // muestrea y la dirección hacia el sol. Un lanzador solo hace falta si su
    // sombra (su caja barrida en sentido contrario al sol) cae en ese tramo.
    struct ShadowReceivers {
        render::Frustum slice;
        glm::vec3 sun_dir{0.0f, 1.0f, 0.0f};
    };

    // Pase de sombra: las teselas a la distancia de draw() que cortan el
    // volumen ortográfico de una cascada del sol y cuya sombra cae en su tramo
    // de receptores (kShadowVegVert activo), con el mismo LOD que en pantalla
    // más `lod_bias` niveles.
    void draw_casters(const render::Frustum& light, const ShadowReceivers& receivers,
                      const glm::vec3& camera_pos, float max_distance, int lod_bias = 0) const;

    size_t total_instances() const { return total_instances_; }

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
        std::vector<Batch> batches_far;  // árboles y rocas
        std::vector<Batch> batches_near; // matas y arbustos
        Cell() {
            tile_min.fill(glm::vec3{1e9f});
            tile_max.fill(glm::vec3{-1e9f});
        }
    };

    void upload_canopy(const CanopyAccumulator& canopy);
    void draw_cells(const render::Frustum& volume, const ShadowReceivers* receivers,
                    const glm::vec3& camera_pos, float max_distance, int lod_bias,
                    DrawStats& stats) const;
    void emit_batches(const std::vector<Batch>& batches,
                      const std::array<int, kTilesPerCell>& lods, size_t& triangles) const;

    mutable DrawStats main_stats_;
    mutable DrawStats shadow_stats_;

    std::vector<Cell> cells_;
    render::MultiDrawBuffers buffers_;
    mutable std::vector<render::DrawElementsCommand> commands_; // reutilizado
    GLuint canopy_texture_ = 0;
    size_t total_instances_ = 0;
    TypeCounts counts_;
};

} // namespace veg
