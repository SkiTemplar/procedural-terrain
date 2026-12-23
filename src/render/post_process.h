#pragma once

#include "render/color_grade.h"
#include "render/finish_settings.h"
#include "render/shader.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <functional>
#include <vector>

namespace render {

// Lo que el acabado necesita saber del fotograma y del mundo.
struct FinishView {
    glm::mat4 view{1.0f};
    glm::mat4 proj{1.0f};
    glm::vec3 camera_pos{0.0f};
    glm::vec3 camera_forward{0.0f, 0.0f, -1.0f};
    ColorGrade grade; // solo se usa con su interruptor encendido
    // Bruma baja: textura RG32F del campo (cota del fondo, humedad), semilado
    // del dominio e intensidad del mundo. Textura 0 = sin bruma.
    GLuint fog_field = 0;
    float domain_half_m = 1.0f;
    float ground_fog = 0.0f;
    // Uniforms del cielo del mundo (render/atmosphere_glsl.h).
    std::function<void(const Shader&)> set_sky;
    // Liga el mapa de sombras y sus uniforms (render/shadow_shaders.h).
    std::function<void(const Shader&)> set_shadows;
};

// Acabado de imagen. La escena se dibuja en radiancia HDR lineal sobre un
// framebuffer propio con el MSAA del destino; finish() la resuelve, le suma
// los efectos activos y escribe el resultado, con la curva tonal, en el
// framebuffer que estaba ligado al llamar a begin_scene().
class PostProcess {
public:
    PostProcess();
    ~PostProcess();

    PostProcess(const PostProcess&) = delete;
    PostProcess& operator=(const PostProcess&) = delete;

    // Toma tamaño y número de muestras del framebuffer ligado y liga el HDR.
    void begin_scene();
    void finish(const FinishSettings& settings, const FinishView& view);

private:
    struct Target {
        GLuint fbo = 0;
        GLuint texture = 0;
        int width = 0;
        int height = 0;
    };

    void render_half_depth(const FinishView& view) const;
    void render_ambient_occlusion(const FinishView& view) const;
    void render_ground_fog(const FinishSettings& settings, const FinishView& view) const;
    void blur_half(const Target& src, const Target& dst) const;

    Shader resolve_;
    Shader bloom_down_;
    Shader bloom_up_;
    Shader final_;
    Shader half_depth_shader_;
    Shader fog_shader_;
    Shader ao_shader_;
    Shader half_blur_;
    GLuint vao_ = 0;

    int width_ = 0;
    int height_ = 0;
    int samples_ = 0;
    GLuint scene_fbo_ = 0;
    GLuint scene_color_ = 0;
    GLuint scene_depth_ = 0;
    Target hdr_;
    Target half_depth_; // profundidad de vista (m)
    Target fog_;        // luz dispersada y transmitancia
    Target fog_raw_;    // ídem, sin filtrar el tramado de los rayos
    Target ao_;
    Target ao_raw_;
    std::vector<Target> bloom_; // de media resolución hacia abajo

    GLint output_fbo_ = 0;
    GLint output_viewport_[4] = {0, 0, 0, 0};

    void resize(int width, int height, int samples);
    void release();
    void draw_to(const Target& target) const;
    void render_bloom() const;
    static Target make_target(int width, int height, GLenum format);
    static void release(Target& target);
};

} // namespace render
