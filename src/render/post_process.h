#pragma once

#include "render/color_grade.h"
#include "render/finish_settings.h"
#include "render/shader.h"

#include <glad/glad.h>

#include <vector>

namespace render {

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
    // `grade`: la del mundo; solo se usa con su interruptor encendido.
    void finish(const FinishSettings& settings, const ColorGrade& grade);

private:
    struct Target {
        GLuint fbo = 0;
        GLuint texture = 0;
        int width = 0;
        int height = 0;
    };

    Shader resolve_;
    Shader bloom_down_;
    Shader bloom_up_;
    Shader final_;
    GLuint vao_ = 0;

    int width_ = 0;
    int height_ = 0;
    int samples_ = 0;
    GLuint scene_fbo_ = 0;
    GLuint scene_color_ = 0;
    GLuint scene_depth_ = 0;
    Target hdr_;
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
