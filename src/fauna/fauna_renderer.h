#pragma once

#include "fauna/flocks.h"
#include "fauna/species.h"
#include "render/frustum.h"
#include "render/shader.h"
#include "terrain/generator.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <array>
#include <vector>

namespace fauna {

// Programa de dibujo de la fauna. Lo posee quien fija los uniforms comunes
// (cámara, cielo y sombras).
[[nodiscard]] render::Shader make_shader();

// Fauna aérea del mundo: decide las bandadas al construirse y, en cada
// fotograma, sube la pose de las visibles y las dibuja instanciadas, un lote
// por especie. Una especie cuyo modelo no carga avisa por stderr y no sale.
class FaunaRenderer {
public:
    explicit FaunaRenderer(const terrain::TerrainData& data);
    ~FaunaRenderer();

    FaunaRenderer(const FaunaRenderer&) = delete;
    FaunaRenderer& operator=(const FaunaRenderer&) = delete;

    // `shader` (make_shader) debe estar en uso con los uniforms comunes.
    void draw(const render::Shader& shader, const render::Frustum& frustum,
              const glm::vec3& camera, double time_s);

private:
    struct Instance {
        glm::vec4 pos_scale;
        glm::vec4 forward_bank;
        glm::vec4 wing; // fase, potencia, tono
    };
    // Tramo del buffer común de vértices e índices; vacío = sin modelo.
    struct Batch {
        GLsizei index_count = 0;
        GLuint first_index = 0;
        GLint base_vertex = 0;
    };

    std::vector<Flock> flocks_;
    Butterflies butterflies_;
    std::array<Batch, kSpeciesCount> batches_{};
    // Listas del fotograma: se vacían en cada draw() y conservan la capacidad.
    std::array<std::vector<Instance>, kSpeciesCount> visible_;
    std::vector<Instance> upload_;
    std::vector<Flock> nearby_;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint ebo_ = 0;
    GLuint instance_vbo_ = 0;

    // El resumen del hábitat solo hace falta al repartir la fauna.
    FaunaRenderer(const terrain::TerrainData& data, const HabitatGrid& habitat);
    void load_models();
    void create_buffers();
    void collect(const Flock& flock, const render::Frustum& frustum, const glm::vec3& camera,
                 double time_s);
};

} // namespace fauna
