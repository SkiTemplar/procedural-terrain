#pragma once

#include "render/instanced_mesh.h"
#include "render/mesh.h"
#include "render/mesh_weld.h"
#include "render/occlusion.h"

#include <glad/glad.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace render {

// Geometría de un nivel de detalle (vista no propietaria).
struct MeshLodView {
    const std::vector<Vertex>* vertices = nullptr;
    const std::vector<std::uint32_t>* indices = nullptr;
};

inline constexpr int kMaxMeshLods = 3;

// Tramo de una malla registrada en el buffer común. Dos listas de índices
// sobre los mismos vértices: la de color (vértices soldados por posición y
// color, para el pase principal) y la de sombra (soldados solo por posición:
// el pase de profundidad no lee el color y comparte más).
struct LodRange {
    GLuint index_count = 0;
    GLuint first_index = 0;
    GLuint shadow_index_count = 0;
    GLuint shadow_first_index = 0;
    GLint base_vertex = 0;
};

struct MeshLods {
    std::array<LodRange, kMaxMeshLods> lods{};
    int lod_count = 0;

    // El nivel pedido o, si no existe, el más simple disponible.
    const LodRange& lod(int level) const {
        const int l = level < 0 ? 0 : (level >= lod_count ? lod_count - 1 : level);
        return lods[static_cast<std::size_t>(l)];
    }
};

// Comando de glMultiDrawElementsIndirect (layout fijado por GL 4.3).
struct DrawElementsCommand {
    GLuint count;
    GLuint instance_count;
    GLuint first_index;
    GLint base_vertex;
    GLuint base_instance;
};

// Todas las mallas (con sus LOD) en un VBO/EBO y todas las instancias en un
// único buffer, bajo un solo VAO: un pase entero se dibuja con una llamada
// glMultiDrawElementsIndirect cuyos comandos eligen malla, LOD y tramo de
// instancias. Uso: add_mesh() de todas las mallas, upload_geometry(),
// allocate_instances(total), upload_instances() por tramo y draw() por pase.
// RAII, no copiable ni movible (lo posee quien lo construye).
class MultiDrawBuffers {
public:
    MultiDrawBuffers() = default;
    ~MultiDrawBuffers() {
        if (vao_ != 0) {
            glDeleteVertexArrays(1, &vao_);
            const GLuint buffers[] = {vbo_, ebo_, instance_vbo_, indirect_, boxes_, original_};
            glDeleteBuffers(6, buffers);
        }
    }
    MultiDrawBuffers(const MultiDrawBuffers&) = delete;
    MultiDrawBuffers& operator=(const MultiDrawBuffers&) = delete;

    // Registra una malla (lods[0] el de más detalle) y devuelve su id. Cada
    // nivel se suelda (weld_mesh); debe tener menos de 65536 vértices.
    int add_mesh(const std::vector<MeshLodView>& lods) {
        MeshLods m;
        for (const MeshLodView& v : lods) {
            if (m.lod_count == kMaxMeshLods || v.vertices == nullptr || v.indices == nullptr
                || v.indices->empty() || v.vertices->size() > 0xFFFFu) {
                break;
            }
            const WeldedMesh w = weld_mesh(*v.vertices, *v.indices);
            LodRange& r = m.lods[static_cast<std::size_t>(m.lod_count++)];
            r.base_vertex = static_cast<GLint>(vertices_.size());
            r.index_count = static_cast<GLuint>(w.indices.size());
            r.first_index = static_cast<GLuint>(indices_.size());
            indices_.insert(indices_.end(), w.indices.begin(), w.indices.end());
            r.shadow_index_count = static_cast<GLuint>(w.shadow_indices.size());
            r.shadow_first_index = static_cast<GLuint>(indices_.size());
            indices_.insert(indices_.end(), w.shadow_indices.begin(), w.shadow_indices.end());
            vertices_.insert(vertices_.end(), w.vertices.begin(), w.vertices.end());
        }
        meshes_.push_back(m);
        return static_cast<int>(meshes_.size()) - 1;
    }

    const MeshLods& mesh(int id) const { return meshes_[static_cast<std::size_t>(id)]; }

    // Crea el VAO y sube la geometría registrada (libera la copia en CPU).
    void upload_geometry() {
        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &vbo_);
        glGenBuffers(1, &ebo_);
        glGenBuffers(1, &instance_vbo_);
        glGenBuffers(1, &indirect_);
        glGenBuffers(1, &boxes_);
        glGenBuffers(1, &original_);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(vertices_.size() * sizeof(PackedVertex)),
                     vertices_.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(PackedVertex),
                              reinterpret_cast<void*>(offsetof(PackedVertex, position)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(PackedVertex),
                              reinterpret_cast<void*>(offsetof(PackedVertex, color)));
        glBindBuffer(GL_ARRAY_BUFFER, instance_vbo_);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Instance),
                              reinterpret_cast<void*>(offsetof(Instance, pos_scale)));
        glVertexAttribDivisor(2, 1);
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(Instance),
                              reinterpret_cast<void*>(offsetof(Instance, tint_yaw)));
        glVertexAttribDivisor(3, 1);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo_);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                     static_cast<GLsizeiptr>(indices_.size() * sizeof(std::uint16_t)),
                     indices_.data(), GL_STATIC_DRAW);
        glBindVertexArray(0);
        vertices_ = {};
        indices_ = {};
    }

    // Reserva el buffer de instancias en dos regiones consecutivas: la
    // primera de `first_region` instancias y la segunda con el resto, para que
    // el shader distinga un grupo por el índice de instancia (gl_BaseInstance
    // + gl_InstanceID >= second_region_start()).
    void allocate_instances(std::size_t total, std::size_t first_region) {
        glBindBuffer(GL_ARRAY_BUFFER, instance_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(total * sizeof(Instance)), nullptr,
                     GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        cursor_ = {0, first_region};
        end_ = {first_region, total};
    }

    std::size_t second_region_start() const { return end_[0]; }

    // Copia un tramo de instancias al final de su región; devuelve su primera.
    GLuint upload_instances(const std::vector<Instance>& instances, int region = 0) {
        const auto r = static_cast<std::size_t>(region != 0 ? 1 : 0);
        const auto first = static_cast<GLuint>(cursor_[r]);
        if (instances.empty() || cursor_[r] + instances.size() > end_[r]) {
            return first;
        }
        glBindBuffer(GL_ARRAY_BUFFER, instance_vbo_);
        glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(cursor_[r] * sizeof(Instance)),
                        static_cast<GLsizeiptr>(instances.size() * sizeof(Instance)),
                        instances.data());
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        cursor_[r] += instances.size();
        return first;
    }

    // Un pase: sube los comandos (huérfano el buffer anterior) y los dibuja
    // con una sola llamada. Con `culler` válido y una caja por comando
    // (`boxes`: mínimo y máximo, 2 vec4 por comando) el pase va en dos
    // pasadas (OcclusionCuller): primero lo que el fotograma anterior no da
    // por tapado y después lo que esa predicción quitó y sí se ve en este.
    // El framebuffer ligado tiene que ser el del fotograma.
    void draw(const std::vector<DrawElementsCommand>& commands,
              const std::vector<glm::vec4>* boxes = nullptr,
              OcclusionCuller* culler = nullptr) const {
        if (commands.empty() || vao_ == 0) {
            return;
        }
        const auto count = static_cast<GLsizei>(commands.size());
        const auto bytes =
            static_cast<GLsizeiptr>(commands.size() * sizeof(DrawElementsCommand));
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, indirect_);
        glBufferData(GL_DRAW_INDIRECT_BUFFER, bytes, commands.data(), GL_STREAM_DRAW);
        const bool two_pass = culler != nullptr && culler->valid() && boxes != nullptr
                           && boxes->size() == 2 * commands.size();
        if (two_pass) {
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, boxes_);
            glBufferData(GL_SHADER_STORAGE_BUFFER,
                         static_cast<GLsizeiptr>(boxes->size() * sizeof(glm::vec4)),
                         boxes->data(), GL_STREAM_DRAW);
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, original_);
            glBufferData(GL_SHADER_STORAGE_BUFFER, bytes, commands.data(), GL_STREAM_DRAW);
            glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
            culler->cull(indirect_, boxes_, static_cast<GLuint>(count));
        }
        glBindVertexArray(vao_);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, indirect_);
        glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_SHORT, nullptr, count, 0);
        if (two_pass) {
            culler->refine(indirect_, original_, boxes_, static_cast<GLuint>(count));
            glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_SHORT, nullptr, count, 0);
        }
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        glBindVertexArray(0);
    }

private:
    std::vector<PackedVertex> vertices_;
    std::vector<std::uint16_t> indices_;
    std::vector<MeshLods> meshes_;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint ebo_ = 0;
    GLuint instance_vbo_ = 0;
    GLuint indirect_ = 0;
    GLuint boxes_ = 0;
    GLuint original_ = 0; // copia intacta de los comandos (segunda pasada)
    std::array<std::size_t, 2> cursor_{0, 0};
    std::array<std::size_t, 2> end_{0, 0};
};

} // namespace render
