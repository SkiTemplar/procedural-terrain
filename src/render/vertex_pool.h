#pragma once

#include "render/mesh.h"

#include <glad/glad.h>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <vector>

namespace render {

// Tramo de vértices dentro de un VertexPool (en vértices, no en bytes).
struct VertexRange {
    GLuint first = 0;
    GLuint count = 0;
};

// Comando de glMultiDrawArraysIndirect (layout fijado por GL 4.3).
struct DrawArraysCommand {
    GLuint count;
    GLuint instance_count;
    GLuint first;
    GLuint base_instance;
};

// Reparto de un buffer en tramos: primer hueco que cabe y fusión de huecos
// contiguos al liberar. Solo contabilidad (sin OpenGL), en unidades
// abstractas (aquí, vértices).
class RangeAllocator {
public:
    explicit RangeAllocator(std::size_t capacity = 0) { grow(capacity); }

    std::size_t capacity() const { return capacity_; }

    // Primer hueco donde cabe `count`; false si no hay ninguno.
    bool allocate(std::size_t count, std::size_t& offset) {
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            if (it->second >= count) {
                offset = it->first;
                const std::size_t rest = it->second - count;
                free_.erase(it);
                if (rest > 0) {
                    free_.emplace(offset + count, rest);
                }
                return true;
            }
        }
        return false;
    }

    void release(std::size_t offset, std::size_t count) {
        if (count == 0) {
            return;
        }
        auto it = free_.emplace(offset, count).first;
        // Fusión con el hueco siguiente y con el anterior.
        const auto next = std::next(it);
        if (next != free_.end() && it->first + it->second == next->first) {
            it->second += next->second;
            free_.erase(next);
        }
        if (it != free_.begin()) {
            const auto prev = std::prev(it);
            if (prev->first + prev->second == it->first) {
                prev->second += it->second;
                free_.erase(it);
            }
        }
    }

    // Añade capacidad al final (el contenido existente no se mueve).
    void grow(std::size_t extra) {
        if (extra == 0) {
            return;
        }
        release(capacity_, extra);
        capacity_ += extra;
    }

    std::size_t free_total() const {
        std::size_t n = 0;
        for (const auto& [offset, size] : free_) {
            n += size;
        }
        return n;
    }

private:
    std::size_t capacity_ = 0;
    std::map<std::size_t, std::size_t> free_; // offset -> tamaño del hueco
};

// Mallas no indexadas (sopas de triángulos con render::Vertex) en un único
// VBO bajo un solo VAO: un pase entero se dibuja con una llamada
// glMultiDrawArraysIndirect, sin cambiar de VAO por malla. Los tramos se
// reservan y liberan al reconstruir; si no cabe uno, el buffer crece
// (copia en GPU). RAII, no copiable ni movible.
class VertexPool {
public:
    explicit VertexPool(std::size_t initial_vertices) : alloc_(0) {
        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &indirect_);
        resize(std::max<std::size_t>(initial_vertices, 1));
    }
    ~VertexPool() {
        glDeleteVertexArrays(1, &vao_);
        glDeleteBuffers(1, &vbo_);
        glDeleteBuffers(1, &indirect_);
    }
    VertexPool(const VertexPool&) = delete;
    VertexPool& operator=(const VertexPool&) = delete;

    VertexRange add(const std::vector<Vertex>& vertices) {
        std::size_t offset = 0;
        if (!alloc_.allocate(vertices.size(), offset)) {
            resize(std::max(alloc_.capacity() * 3 / 2, alloc_.capacity() + vertices.size()));
            alloc_.allocate(vertices.size(), offset);
        }
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(offset * sizeof(Vertex)),
                        static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)),
                        vertices.data());
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        return {static_cast<GLuint>(offset), static_cast<GLuint>(vertices.size())};
    }

    void remove(const VertexRange& r) { alloc_.release(r.first, r.count); }

    // Un pase: sube los comandos (huérfano el buffer anterior) y dibuja.
    void draw(const std::vector<DrawArraysCommand>& commands) const {
        if (commands.empty()) {
            return;
        }
        glBindVertexArray(vao_);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, indirect_);
        glBufferData(GL_DRAW_INDIRECT_BUFFER,
                     static_cast<GLsizeiptr>(commands.size() * sizeof(DrawArraysCommand)),
                     commands.data(), GL_STREAM_DRAW);
        glMultiDrawArraysIndirect(GL_TRIANGLES, nullptr, static_cast<GLsizei>(commands.size()),
                                  0);
        glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
        glBindVertexArray(0);
    }

private:
    // Nuevo VBO de `vertices` de capacidad con el contenido del anterior.
    void resize(std::size_t vertices) {
        GLuint next = 0;
        glGenBuffers(1, &next);
        glBindBuffer(GL_COPY_WRITE_BUFFER, next);
        glBufferData(GL_COPY_WRITE_BUFFER, static_cast<GLsizeiptr>(vertices * sizeof(Vertex)),
                     nullptr, GL_STATIC_DRAW);
        if (vbo_ != 0) {
            glBindBuffer(GL_COPY_READ_BUFFER, vbo_);
            glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0,
                                static_cast<GLsizeiptr>(alloc_.capacity() * sizeof(Vertex)));
            glDeleteBuffers(1, &vbo_);
        }
        glBindBuffer(GL_COPY_READ_BUFFER, 0);
        glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
        alloc_.grow(vertices - alloc_.capacity());
        vbo_ = next;
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, vbo_);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, position)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, color)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, normal)));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex),
                              reinterpret_cast<void*>(offsetof(Vertex, light)));
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    RangeAllocator alloc_;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint indirect_ = 0;
};

} // namespace render
