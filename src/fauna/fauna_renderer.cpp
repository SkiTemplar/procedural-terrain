#include "fauna/fauna_renderer.h"

#include "fauna/fauna_shaders.h"
#include "fauna/random.h"
#include "render/mesh.h"
#include "veg/model_loader.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>

namespace fauna {

namespace {

// Franja final de la distancia de dibujo en que el ave encoge hasta cero.
constexpr float kFadeStart = 0.80f;
constexpr GLuint kInstanceBinding = 1;

template <typename T>
GLsizeiptr byte_size(const std::vector<T>& v) {
    return static_cast<GLsizeiptr>(v.size() * sizeof(T));
}

void bind_attribute(GLuint vao, GLuint location, GLint components, std::size_t offset,
                    GLuint binding) {
    glEnableVertexArrayAttrib(vao, location);
    glVertexArrayAttribFormat(vao, location, components, GL_FLOAT, GL_FALSE,
                              static_cast<GLuint>(offset));
    glVertexArrayAttribBinding(vao, location, binding);
}

void set_species_uniforms(const render::Shader& shader, const SpeciesTraits& t) {
    const float half = 0.5f * t.span_m;
    glUniform2f(shader.uniform_location("u_joints"), t.shoulder * half, t.elbow * half);
    shader.set_vec3("u_beat", {t.beat_rad, t.glide_arm_rad, t.glide_hand_rad});
}

} // namespace

render::Shader make_shader() {
    return render::Shader(kFaunaVert, kFaunaFrag);
}

FaunaRenderer::FaunaRenderer(const terrain::TerrainData& data)
    : FaunaRenderer(data, HabitatGrid(data)) {}

FaunaRenderer::FaunaRenderer(const terrain::TerrainData& data, const HabitatGrid& habitat)
    : flocks_(place_flocks(data, habitat)), butterflies_(data, habitat) {
    if (!flocks_.empty() || butterflies_.habitat_cells() > 0) {
        load_models();
    }
}

FaunaRenderer::~FaunaRenderer() {
    glDeleteVertexArrays(1, &vao_);
    glDeleteBuffers(1, &vbo_);
    glDeleteBuffers(1, &ebo_);
    glDeleteBuffers(1, &instance_vbo_);
}

void FaunaRenderer::load_models() {
    const auto dir = veg::find_models_directory(std::filesystem::current_path());
    if (!dir) {
        std::cerr << "AVISO: no se encuentra assets/models; mundo sin fauna\n";
        return;
    }
    std::vector<render::Vertex> vertices;
    std::vector<std::uint32_t> indices;
    for (std::size_t s = 0; s < kSpeciesCount; ++s) {
        const std::string name(kSpeciesTraits[s].asset);
        const veg::ModelFileResult file = veg::load_glb_file(*dir / "fauna" / (name + ".glb"));
        const auto mesh = std::find_if(file.meshes.begin(), file.meshes.end(),
                                       [&](const veg::NamedModel& m) { return m.name == name; });
        if (!file.ok() || mesh == file.meshes.end()) {
            std::cerr << "AVISO: " << (file.ok() ? "falta la malla " + name : file.error)
                      << "; mundo sin esa especie\n";
            continue;
        }
        batches_[s] = {static_cast<GLsizei>(mesh->data.indices.size()),
                       static_cast<GLuint>(indices.size()), static_cast<GLint>(vertices.size())};
        vertices.insert(vertices.end(), mesh->data.vertices.begin(), mesh->data.vertices.end());
        indices.insert(indices.end(), mesh->data.indices.begin(), mesh->data.indices.end());
    }
    if (indices.empty()) {
        return;
    }
    create_buffers();
    glNamedBufferStorage(vbo_, byte_size(vertices), vertices.data(), 0);
    glNamedBufferStorage(ebo_, byte_size(indices), indices.data(), 0);
}

void FaunaRenderer::create_buffers() {
    glCreateVertexArrays(1, &vao_);
    glCreateBuffers(1, &vbo_);
    glCreateBuffers(1, &ebo_);
    glCreateBuffers(1, &instance_vbo_);
    glVertexArrayVertexBuffer(vao_, 0, vbo_, 0, sizeof(render::Vertex));
    glVertexArrayVertexBuffer(vao_, kInstanceBinding, instance_vbo_, 0, sizeof(Instance));
    glVertexArrayBindingDivisor(vao_, kInstanceBinding, 1);
    glVertexArrayElementBuffer(vao_, ebo_);
    bind_attribute(vao_, 0, 3, offsetof(render::Vertex, position), 0);
    bind_attribute(vao_, 1, 3, offsetof(render::Vertex, color), 0);
    bind_attribute(vao_, 2, 3, offsetof(render::Vertex, normal), 0);
    bind_attribute(vao_, 3, 4, offsetof(Instance, pos_scale), kInstanceBinding);
    bind_attribute(vao_, 4, 4, offsetof(Instance, forward_bank), kInstanceBinding);
    bind_attribute(vao_, 5, 4, offsetof(Instance, wing), kInstanceBinding);
}

void FaunaRenderer::collect(const Flock& flock, const render::Frustum& frustum,
                            const glm::vec3& camera, double time_s) {
    const auto species = static_cast<std::size_t>(flock.species);
    const float reach = kSpeciesTraits[species].draw_distance_m;
    if (batches_[species].index_count == 0
        || glm::distance(flock.center, camera) > flock.radius + reach
        || !frustum.intersects(flock.center - flock.radius, flock.center + flock.radius)) {
        return;
    }
    for (int i = 0; i < flock.count; ++i) {
        const Pose p = pose(flock, i, time_s);
        const float dist = glm::distance(p.position, camera);
        const float half = kSpeciesTraits[species].span_m;
        if (dist > reach || !frustum.intersects(p.position - half, p.position + half)) {
            continue;
        }
        const float fade = 1.0f - glm::smoothstep(kFadeStart * reach, reach, dist);
        const float tone = range(mix(flock.seed, static_cast<std::uint32_t>(i)), 0x746F6E65u,
                                 0.90f, 1.10f);
        visible_[species].push_back({glm::vec4(p.position, p.scale * fade),
                                     glm::vec4(p.forward, p.bank),
                                     glm::vec4(p.wing_phase, p.wing_power, tone, 0.0f)});
    }
}

void FaunaRenderer::draw(const render::Shader& shader, const render::Frustum& frustum,
                         const glm::vec3& camera, double time_s) {
    if (vao_ == 0) {
        return;
    }
    for (std::vector<Instance>& list : visible_) {
        list.clear();
    }
    nearby_.clear();
    butterflies_.gather(camera, traits(Species::Morpho).draw_distance_m, nearby_);
    for (const std::vector<Flock>* group : {&flocks_, &nearby_}) {
        for (const Flock& flock : *group) {
            collect(flock, frustum, camera, time_s);
        }
    }
    upload_.clear();
    for (const std::vector<Instance>& list : visible_) {
        upload_.insert(upload_.end(), list.begin(), list.end());
    }
    if (upload_.empty()) {
        return;
    }
    // Reserva nueva en cada fotograma: no espera a que la GPU suelte la anterior.
    glNamedBufferData(instance_vbo_, byte_size(upload_), upload_.data(), GL_STREAM_DRAW);

    // Haz y envés son láminas coincidentes: solo se dibuja la que da la cara.
    const GLboolean was_culling = glIsEnabled(GL_CULL_FACE);
    glEnable(GL_CULL_FACE);
    glBindVertexArray(vao_);
    GLuint first = 0;
    for (std::size_t s = 0; s < kSpeciesCount; ++s) {
        const auto count = static_cast<GLsizei>(visible_[s].size());
        if (count == 0) {
            continue;
        }
        const Batch& b = batches_[s];
        set_species_uniforms(shader, kSpeciesTraits[s]);
        glDrawElementsInstancedBaseVertexBaseInstance(
            GL_TRIANGLES, b.index_count, GL_UNSIGNED_INT,
            reinterpret_cast<const void*>(static_cast<std::uintptr_t>(b.first_index)
                                          * sizeof(std::uint32_t)),
            count, b.base_vertex, first);
        first += static_cast<GLuint>(count);
    }
    glBindVertexArray(0);
    if (!was_culling) {
        glDisable(GL_CULL_FACE);
    }
}

} // namespace fauna
