#pragma once

#include "render/instanced_mesh.h"
#include "render/mesh.h"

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

// Tramo de una malla registrada en el buffer común.
struct LodRange {
    GLuint index_count = 0;
    GLuint first_index = 0;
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
            const GLuint buffers[] = {vbo_, ebo_, instance_vbo_, indirect_};
            glDeleteBuffers(4, buffers);
        }
    }
    MultiDrawBuffers(const MultiDrawBuffers&) = delete;
    MultiDrawBuffers& operator=(const MultiDrawBuffers&) = delete;

    // Registra una malla (lods[0] el de más detalle) y devuelve su id.
    int add_mesh(const std::vector<MeshLodView>& lods) {
        MeshLods m;
        for (const MeshLodView& v : lods) {
            if (m.lod_count == kMaxMeshLods || v.vertices == nullptr || v.indices == nullptr
                || v.indices->empty()) {
                break;
            }
            LodRange& r = m.lods[static_cast<std::size_t>(m.lod_count++)];
            r.index_count = static_cast<GLuint>(v.indices->size());
            r.first_index = static_cast<GLuint>(indices_.size());
            r.base_vertex = static_cast<GLint>(vertices_.size());
            vertices_.insert(vertices_.end(), v.vertices->begin(), v.vertices->end());
            indices_.insert(indices_.end(), v.indices->begin(), v.indices->end());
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
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices_.size() * sizeof(Vertex)),
                     vertices_.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, position)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, color)));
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
                     static_cast<GLsizeiptr>(indices_.size() * sizeof(std::uint32_t)),
                     indices_.data(), GL_STATIC_DRAW);
        glBindVertexArray(0);
        vertices_ = {};
        indices_ = {};
    }

    void allocate_instances(std::size_t total) {
        glBindBuffer(GL_ARRAY_BUFFER, instance_vbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(total * sizeof(Instance)), nullptr,
                     GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        instance_capacity_ = total;
        instance_count_ = 0;
    }

    // Copia un tramo de instancias al final del buffer; devuelve su primera.
    GLuint upload_instances(const std::vector<Instance>& instances) {
        const auto first = static_cast<GLuint>(instance_count_);
        if (instances.empty() || instance_count_ + instances.size() > instance_capacity_) {
            return first;
        }
        glBindBuffer(GL_ARRAY_BUFFER, instance_vbo_);
        glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(instance_count_ * sizeof(Instance)),
                        static_cast<GLsizeiptr>(instances.size() * sizeof(Instance)),
                        instances.data());
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        instance_count_ += instances.size();
        return first;
    }

    // Un pase: sube los comandos (huérfano el buffer anterior) y los dibuja
    // con una sola llamada.
    void draw(const std::vector<DrawElementsCommand>& commands) const {
        if (commands.empty() || vao_ == 0) {
            return;
        }
        glBindVertexArray(vao_);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, indirect_);
        const auto bytes =
            static_cast<GLsizeiptr>(commands.size() * sizeof(DrawElementsCommand));
        glBufferData(GL_DRAW_INDIRECT_BUFFER, bytes, commands.data(), GL_STREAM_DRAW);
        glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, nullptr,
                                    static_cast<GLsizei>(commands.size()), 0);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        glBindVertexArray(0);
    }

private:
    std::vector<Vertex> vertices_;
    std::vector<std::uint32_t> indices_;
    std::vector<MeshLods> meshes_;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint ebo_ = 0;
    GLuint instance_vbo_ = 0;
    GLuint indirect_ = 0;
    std::size_t instance_capacity_ = 0;
    std::size_t instance_count_ = 0;
};

} // namespace render
