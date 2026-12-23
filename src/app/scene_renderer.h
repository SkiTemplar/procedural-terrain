#pragma once

#include "render/gpu_pass_timer.h"
#include "render/occlusion.h"
#include "render/post_process.h"
#include "render/shader.h"
#include "render/shadow_map.h"

#include <glad/glad.h>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <array>
#include <vector>

namespace render {
class Camera;
class Mesh;
}
namespace ui {
struct DebugState;
}
namespace terrain {
struct SkyParams;
}

namespace app {

struct World;

inline constexpr glm::vec3 kSkyColor{0.53f, 0.71f, 0.92f};

// Dibujo de un frame del mundo (cielo, terreno, vegetación, césped y agua)
// sobre el framebuffer ligado. Lo comparten el bucle interactivo y el modo
// fuera de pantalla (--shots / --record / --bench): mismas pasadas y mismos
// uniforms, así una captura offscreen es exactamente lo que se ve jugando.
class SceneRenderer {
public:
    SceneRenderer();
    ~SceneRenderer();

    SceneRenderer(const SceneRenderer&) = delete;
    SceneRenderer& operator=(const SceneRenderer&) = delete;

    // `time_s` alimenta viento del césped y oleaje (paso fijo en offscreen).
    // `max_rebuilds` = chunks de LOD que se pueden reconstruir en este frame.
    // `world` puede ser nullptr (solo cielo, mientras se genera).
    void draw(World* world, const render::Camera& camera, float aspect,
              ui::DebugState& state, float time_s, int max_rebuilds = 2);

    // Desglose del tiempo de GPU por pase (--bench). Activo, cada draw()
    // marca sus pases; pass_times() espera a las marcas del último draw().
    void set_profiling(bool enabled) { timer_.set_enabled(enabled); }
    std::array<double, render::kGpuPassCount> pass_times() const { return timer_.resolve(); }
    // Triángulos de terreno enviados en el último draw(): pase principal y
    // sombras (todas las cascadas).
    struct TerrainStats {
        std::size_t triangles = 0;
        std::size_t shadow_triangles = 0;
    };
    const TerrainStats& terrain_stats() const { return terrain_stats_; }

private:
    render::GpuPassTimer timer_;
    render::OcclusionCuller occlusion_;
    render::PostProcess post_;
    TerrainStats terrain_stats_;
    render::Shader terrain_shader_;
    render::Shader depth_terrain_shader_;
    render::Shader veg_shader_;
    render::Shader grass_shader_;
    render::Shader fauna_shader_;
    render::Shader water_shader_;
    render::Shader sky_shader_;
    // VAO vacío para el triángulo fullscreen del cielo (core profile exige un
    // VAO ligado aunque el shader no lea atributos: los vértices salen de
    // gl_VertexID).
    GLuint sky_vao_ = 0;
    // Sombras del sol en cascada: pase de profundidad por cascada antes del
    // terreno; terreno, vegetación y césped las reciben.
    render::Shader shadow_terrain_shader_;
    render::Shader shadow_veg_shader_;
    render::ShadowMap shadow_map_;
    render::ShadowCascades cascades_{};

    void draw_scene(World* world, const render::Camera& camera, float aspect,
                    ui::DebugState& state, float time_s, int max_rebuilds);
    void render_shadows(World& world, const render::Camera& camera, float aspect,
                        const ui::DebugState& state, float time_s);
    glm::mat4 receiver_slice(const render::Camera& camera, float aspect, int cascade) const;
    void set_shadow_uniforms(const render::Shader& shader, const render::Camera& camera,
                             bool enabled) const;
    void draw_sky(const render::Camera& camera, float aspect,
                  const ui::DebugState& state, float airless,
                  const terrain::SkyParams& sky);
    void draw_water(World& world, const render::Camera& camera, float aspect,
                    const ui::DebugState& state, float time_s);
};

} // namespace app
