#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace render {

// Vértice de la vegetación: solo lo que lee kVegVert (24 B frente a los 44 de
// render::Vertex, que lleva normal y luz del terreno).
struct PackedVertex {
    glm::vec3 position;
    glm::vec3 color;
};

// Soldadura de vértices de una malla con sombreado plano. El fragment saca la
// normal de las derivadas de la posición y el color va `flat`: solo cuenta el
// color del vértice provocador (el último del triángulo, convención por
// defecto de GL). Así los triángulos comparten posición y cada uno rota sus
// índices (sin cambiar el sentido de giro) para que su último vértice lleve
// su color; solo se duplica una posición cuando sus tres esquinas ya llevan
// otro color. La imagen no cambia y el kit pasa de ~2,9 a ~1,1 vértices por
// triángulo. Devuelve los vértices y los índices (locales, 16 bits) de color y
// de sombra (estos, soldados solo por posición).
struct WeldedMesh {
    std::vector<PackedVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::vector<std::uint16_t> shadow_indices;
};

// VertexT: cualquier tipo con miembros glm::vec3 `position` y `color`.
template <typename VertexT>
WeldedMesh weld_mesh(const std::vector<VertexT>& vertices,
                     const std::vector<std::uint32_t>& indices) {
    const auto bits = [](float f) {
        std::uint32_t u = 0;
        std::memcpy(&u, &f, sizeof(u));
        return u;
    };
    const auto same_color = [](const glm::vec3& a, const glm::vec3& b) {
        return a.r == b.r && a.g == b.g && a.b == b.b;
    };
    WeldedMesh out;
    // Posición única -> vértices emitidos con esa posición (uno por color).
    std::map<std::array<std::uint32_t, 3>, std::size_t> position_id;
    std::vector<std::vector<std::uint16_t>> at_position;
    const auto pid_of = [&](const VertexT& v) {
        const std::array<std::uint32_t, 3> key{bits(v.position.x), bits(v.position.y),
                                               bits(v.position.z)};
        const auto [it, added] = position_id.emplace(key, at_position.size());
        if (added) {
            at_position.emplace_back();
        }
        return it->second;
    };
    const auto emit = [&](std::size_t pid, const VertexT& v) {
        const auto id = static_cast<std::uint16_t>(out.vertices.size());
        out.vertices.push_back({v.position, v.color});
        at_position[pid].push_back(id);
        return id;
    };
    // Vértice de la posición con ese color, o ninguno (0xFFFF).
    const auto with_color = [&](std::size_t pid, const glm::vec3& c) -> std::uint16_t {
        for (const std::uint16_t id : at_position[pid]) {
            if (same_color(out.vertices[id].color, c)) {
                return id;
            }
        }
        return 0xFFFFu;
    };
    out.indices.reserve(indices.size());
    out.shadow_indices.reserve(indices.size());
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
        const VertexT* corner[3] = {&vertices[indices[t]], &vertices[indices[t + 1]],
                                   &vertices[indices[t + 2]]};
        const std::size_t pid[3] = {pid_of(*corner[0]), pid_of(*corner[1]), pid_of(*corner[2])};
        const glm::vec3 face = corner[2]->color; // color que pinta hoy el triángulo
        // Esquina que hará de provocadora: la que ya tenga el color de la cara
        // o esté libre, por este orden de preferencia (2 = sin rotar).
        int k = -1;
        std::uint16_t provoking = 0xFFFFu;
        for (const int c : {2, 0, 1}) {
            provoking = with_color(pid[c], face);
            if (provoking != 0xFFFFu || at_position[pid[c]].empty()) {
                k = c;
                break;
            }
        }
        if (k < 0) {
            k = 2;
        }
        if (provoking == 0xFFFFu) {
            VertexT v = *corner[k];
            v.color = face;
            provoking = emit(pid[k], v);
        }
        std::uint16_t id[3] = {0, 0, 0};
        for (int c = 0; c < 3; ++c) {
            if (c == k) {
                id[c] = provoking;
            } else if (at_position[pid[c]].empty()) {
                id[c] = emit(pid[c], *corner[c]);
            } else {
                id[c] = at_position[pid[c]].front();
            }
        }
        // Rotación que deja la esquina k al final sin invertir el giro.
        const int first = (k + 1) % 3;
        for (int c = 0; c < 3; ++c) {
            const int src = (first + c) % 3;
            out.indices.push_back(id[src]);
            out.shadow_indices.push_back(at_position[pid[src]].front());
        }
    }
    return out;
}

} // namespace render
