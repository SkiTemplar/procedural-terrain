#pragma once

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace render {

// Recorte por oclusión en dos pasadas (Hi-Z), todo en la GPU y sin lecturas
// a la CPU.
//
// 1. cull() anula (instance_count = 0) los comandos indirectos cuya caja
//    quedaba entera detrás de lo dibujado en el fotograma anterior. Es solo
//    una predicción: al moverse la cámara, un tronco cercano se desplaza
//    cientos de píxeles y destapa lo que había detrás.
// 2. refine(), tras dibujar la primera pasada, copia la profundidad de este
//    fotograma, reconstruye la pirámide de profundidad máxima y deja en el
//    buffer indirecto solo los comandos que la predicción quitó y que ahora
//    no están tapados. Quien dibuja repite la llamada y el fotograma queda
//    completo: lo único que nunca se dibuja es lo tapado del todo en este
//    mismo fotograma.
//
// Si la cámara salta (más de kMaxMoveM o kMaxTurnDeg entre fotogramas, un
// cambio de tamaño o el primer fotograma) la predicción no vale y la primera
// pasada lo dibuja todo; end_frame() deja la pirámide lista para el siguiente.
class OcclusionCuller {
public:
    static constexpr float kMaxMoveM = 1.0f;
    static constexpr float kMaxTurnDeg = 3.0f;

    OcclusionCuller() {
        reduce_ = compile(kReduceSrc);
        cull_ = compile(kCullSrc);
        glGenFramebuffers(1, &depth_fbo_);
    }
    ~OcclusionCuller() {
        release_textures();
        glDeleteFramebuffers(1, &depth_fbo_);
        glDeleteProgram(reduce_);
        glDeleteProgram(cull_);
    }
    OcclusionCuller(const OcclusionCuller&) = delete;
    OcclusionCuller& operator=(const OcclusionCuller&) = delete;

    // Antes de dibujar el fotograma, con su cámara: ¿vale la pirámide del
    // anterior como predicción?
    void begin_frame(const glm::mat4& view_proj, const glm::vec3& camera_pos,
                     const glm::vec3& forward, int width, int height) {
        const float turn_cos = std::cos(glm::radians(kMaxTurnDeg));
        valid_ = captured_ && width == width_ && height == height_
              && glm::length(camera_pos - captured_pos_) <= kMaxMoveM
              && glm::dot(forward, captured_forward_) >= turn_cos;
        frame_vp_ = view_proj;
        frame_pos_ = camera_pos;
        frame_forward_ = forward;
        frame_width_ = width;
        frame_height_ = height;
        captured_this_frame_ = false;
    }

    bool valid() const { return valid_; }

    // Tras lo opaco, con el framebuffer del fotograma ligado: si ninguna
    // segunda pasada ha capturado ya la profundidad, la captura para el
    // fotograma siguiente.
    void end_frame() {
        if (!captured_this_frame_) {
            capture();
        }
    }

    // Primera pasada: anula los comandos de `indirect`
    // (DrawElementsIndirectCommand, 5 uint) que la pirámide del fotograma
    // anterior da por tapados, según `boxes` (2 vec4 por comando: mínimo y
    // máximo en mundo). Deja la barrera para el dibujo indirecto.
    void cull(GLuint indirect, GLuint boxes, GLuint count) const {
        if (!valid_ || count == 0) {
            return;
        }
        dispatch(indirect, indirect, boxes, count, kModePredict);
    }

    // Segunda pasada, tras dibujar `indirect` ya recortado por cull(): captura
    // la profundidad de este fotograma y deja en `indirect` solo los comandos
    // que cull() anuló y que no están tapados (con el instance_count de
    // `original`, la copia intacta de los comandos). Sin profundidad
    // utilizable se restauran todos los anulados.
    void refine(GLuint indirect, GLuint original, GLuint boxes, GLuint count) {
        if (!valid_ || count == 0) {
            return;
        }
        capture();
        dispatch(indirect, original, boxes, count,
                 captured_ ? kModeRefine : kModeRestoreAll);
    }

private:
    static constexpr int kModePredict = 0;
    static constexpr int kModeRefine = 1;
    static constexpr int kModeRestoreAll = 2;

    // Programa activo y textura 2D de la unidad 0: capture() y dispatch() los
    // usan en mitad de un pase que tiene los suyos puestos.
    class StateGuard {
    public:
        StateGuard() {
            glGetIntegerv(GL_CURRENT_PROGRAM, &program_);
            glGetIntegerv(GL_ACTIVE_TEXTURE, &unit_);
            glActiveTexture(GL_TEXTURE0);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture_);
        }
        ~StateGuard() {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(texture_));
            glActiveTexture(static_cast<GLenum>(unit_));
            glUseProgram(static_cast<GLuint>(program_));
        }
        StateGuard(const StateGuard&) = delete;
        StateGuard& operator=(const StateGuard&) = delete;

    private:
        GLint program_ = 0;
        GLint unit_ = 0;
        GLint texture_ = 0;
    };

    // Copia la profundidad del framebuffer de dibujo ligado y construye la
    // pirámide con la cámara de este fotograma.
    void capture() {
        const StateGuard guard;
        const int width = frame_width_;
        const int height = frame_height_;
        captured_this_frame_ = true;
        GLint src_fbo = 0;
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &src_fbo);
        const GLenum format = depth_format_of(static_cast<GLuint>(src_fbo));
        if (format == 0) {
            captured_ = false;
            return;
        }
        ensure_textures(width, height, format);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(src_fbo));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, depth_fbo_);
        glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_DEPTH_BUFFER_BIT,
                          GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(src_fbo));

        // Nivel 0 desde la profundidad; los siguientes, máximo de 3x3 del
        // anterior (cubre también filas y columnas impares: conservador).
        glUseProgram(reduce_);
        int w = width;
        int h = height;
        for (int level = 0; level < levels_; ++level) {
            const bool from_depth = level == 0;
            glUniform1i(glGetUniformLocation(reduce_, "u_from_depth"), from_depth ? 1 : 0);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, from_depth ? depth_tex_ : hiz_);
            glUniform1i(glGetUniformLocation(reduce_, "u_src_level"), from_depth ? 0 : level - 1);
            glBindImageTexture(0, hiz_, level, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32F);
            glDispatchCompute(static_cast<GLuint>((w + 7) / 8), static_cast<GLuint>((h + 7) / 8),
                              1);
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
            w = std::max(1, w / 2);
            h = std::max(1, h / 2);
        }
        captured_vp_ = frame_vp_;
        captured_pos_ = frame_pos_;
        captured_forward_ = frame_forward_;
        captured_ = true;
    }

    // Recorre los comandos en la GPU con la pirámide vigente y su cámara.
    void dispatch(GLuint indirect, GLuint original, GLuint boxes, GLuint count, int mode) const {
        const StateGuard guard;
        glUseProgram(cull_);
        glUniformMatrix4fv(glGetUniformLocation(cull_, "u_vp"), 1, GL_FALSE,
                           &captured_vp_[0][0]);
        glUniform2f(glGetUniformLocation(cull_, "u_hiz_size"), static_cast<float>(width_),
                    static_cast<float>(height_));
        glUniform1i(glGetUniformLocation(cull_, "u_max_level"), levels_ - 1);
        glUniform1ui(glGetUniformLocation(cull_, "u_count"), count);
        glUniform1i(glGetUniformLocation(cull_, "u_mode"), mode);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, hiz_);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, indirect);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, boxes);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, original);
        glDispatchCompute((count + 63) / 64, 1, 1);
        // La segunda pasada lee como SSBO lo que escribe la primera.
        glMemoryBarrier(GL_COMMAND_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT);
    }

    static constexpr const char* kReduceSrc = R"glsl(
#version 460 core
layout(local_size_x = 8, local_size_y = 8) in;
layout(binding = 0) uniform sampler2D u_src;
layout(r32f, binding = 0) uniform writeonly image2D u_dst;
uniform int u_from_depth;
uniform int u_src_level;
void main() {
    ivec2 dst = ivec2(gl_GlobalInvocationID.xy);
    ivec2 dst_size = imageSize(u_dst);
    if (dst.x >= dst_size.x || dst.y >= dst_size.y) return;
    if (u_from_depth != 0) {
        imageStore(u_dst, dst, vec4(texelFetch(u_src, dst, 0).r));
        return;
    }
    ivec2 src_size = textureSize(u_src, u_src_level);
    float m = 0.0;
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            ivec2 s = min(dst * 2 + ivec2(x, y), src_size - 1);
            m = max(m, texelFetch(u_src, s, u_src_level).r);
        }
    }
    imageStore(u_dst, dst, vec4(m));
}
)glsl";

    static constexpr const char* kCullSrc = R"glsl(
#version 460 core
layout(local_size_x = 64) in;
struct Command { uint count; uint instance_count; uint first_index; int base_vertex; uint base_instance; };
layout(std430, binding = 0) buffer Commands { Command commands[]; };
layout(std430, binding = 1) readonly buffer Boxes { vec4 boxes[]; };
layout(std430, binding = 2) readonly buffer Originals { Command originals[]; };
layout(binding = 0) uniform sampler2D u_hiz;
uniform mat4 u_vp;
uniform vec2 u_hiz_size;
uniform int u_max_level;
uniform uint u_count;
uniform int u_mode; // 0 predicción, 1 segunda pasada, 2 restaurar lo anulado
// ¿La caja queda entera detrás de la profundidad de la pirámide?
bool hidden(vec3 lo, vec3 hi) {
    vec2 smin = vec2(1e9);
    vec2 smax = vec2(-1e9);
    float zmin = 1e9;
    for (int k = 0; k < 8; ++k) {
        vec3 p = vec3((k & 1) != 0 ? hi.x : lo.x, (k & 2) != 0 ? hi.y : lo.y,
                      (k & 4) != 0 ? hi.z : lo.z);
        vec4 c = u_vp * vec4(p, 1.0);
        if (c.w <= 1e-3) return false; // cruza el plano de la cámara: visible
        vec3 ndc = c.xyz / c.w;
        smin = min(smin, ndc.xy);
        smax = max(smax, ndc.xy);
        zmin = min(zmin, ndc.z);
    }
    // Fuera de la vista de la pirámide: sin datos, se deja visible.
    if (smax.x < -1.0 || smax.y < -1.0 || smin.x > 1.0 || smin.y > 1.0) return false;
    vec2 uv0 = clamp(smin * 0.5 + 0.5, 0.0, 1.0);
    vec2 uv1 = clamp(smax * 0.5 + 0.5, 0.0, 1.0);
    vec2 size_px = (uv1 - uv0) * u_hiz_size;
    // Nivel donde el lado mayor mide unos 8 texeles: con el de 2 texeles, un
    // bloque lejano (ancho y bajo, junto al horizonte) leía texeles de 256 px
    // que siempre incluían cielo y nunca quedaba tapado.
    int level = clamp(int(ceil(log2(max(max(size_px.x, size_px.y) / 8.0, 1.0)))), 0, u_max_level);
    // Todos los texeles del rectángulo en ese nivel (como mucho ~9x9).
    vec2 lsize = vec2(textureSize(u_hiz, level));
    ivec2 t0 = clamp(ivec2(uv0 * lsize), ivec2(0), ivec2(lsize) - 1);
    ivec2 t1 = clamp(ivec2(uv1 * lsize), ivec2(0), ivec2(lsize) - 1);
    float occluder = 0.0;
    for (int y = t0.y; y <= t1.y; ++y) {
        for (int x = t0.x; x <= t1.x; ++x) {
            occluder = max(occluder, texelFetch(u_hiz, ivec2(x, y), level).r);
        }
    }
    return zmin * 0.5 + 0.5 > occluder;
}
void main() {
    uint i = gl_GlobalInvocationID.x;
    if (i >= u_count) return;
    vec3 lo = boxes[2u * i].xyz;
    vec3 hi = boxes[2u * i + 1u].xyz;
    if (u_mode == 0) {
        if (hidden(lo, hi)) commands[i].instance_count = 0u;
        return;
    }
    // Segunda pasada: lo ya dibujado no se repite; lo anulado vuelve si no
    // está tapado en este fotograma.
    if (commands[i].instance_count != 0u) {
        commands[i].instance_count = 0u;
    } else if (u_mode == 2 || !hidden(lo, hi)) {
        commands[i].instance_count = originals[i].instance_count;
    }
}
)glsl";

    static GLuint compile(const char* src) {
        const GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
        glShaderSource(shader, 1, &src, nullptr);
        glCompileShader(shader);
        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            glDeleteShader(shader);
            throw std::runtime_error(std::string("compute de oclusión: ") + log);
        }
        const GLuint program = glCreateProgram();
        glAttachShader(program, shader);
        glLinkProgram(program);
        glDeleteShader(shader);
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[2048];
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            glDeleteProgram(program);
            throw std::runtime_error(std::string("compute de oclusión: ") + log);
        }
        return program;
    }

    // Formato de profundidad del framebuffer `fbo` (0 = el de la ventana):
    // el blit de profundidad exige el mismo en origen y destino.
    static GLenum depth_format_of(GLuint fbo) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        const GLenum attachment = fbo == 0 ? GL_DEPTH : GL_DEPTH_ATTACHMENT;
        GLint bits = 0;
        GLint stencil = 0;
        GLint type = 0;
        glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER, attachment,
                                              GL_FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE, &bits);
        glGetFramebufferAttachmentParameteriv(
            GL_READ_FRAMEBUFFER, fbo == 0 ? GL_STENCIL : GL_DEPTH_ATTACHMENT,
            GL_FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE, &stencil);
        glGetFramebufferAttachmentParameteriv(GL_READ_FRAMEBUFFER, attachment,
                                              GL_FRAMEBUFFER_ATTACHMENT_COMPONENT_TYPE, &type);
        if (bits == 32 && type == GL_FLOAT) {
            return stencil > 0 ? GL_DEPTH32F_STENCIL8 : GL_DEPTH_COMPONENT32F;
        }
        if (bits == 24) {
            return stencil > 0 ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24;
        }
        if (bits == 16) {
            return GL_DEPTH_COMPONENT16;
        }
        return 0;
    }

    void ensure_textures(int width, int height, GLenum format) {
        if (width == width_ && height == height_ && format == format_ && hiz_ != 0) {
            return;
        }
        release_textures();
        width_ = width;
        height_ = height;
        format_ = format;
        levels_ = 1 + static_cast<int>(std::floor(std::log2(std::max(width, height))));
        glGenTextures(1, &depth_tex_);
        glBindTexture(GL_TEXTURE_2D, depth_tex_);
        glTexStorage2D(GL_TEXTURE_2D, 1, format, width, height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        if (format == GL_DEPTH24_STENCIL8 || format == GL_DEPTH32F_STENCIL8) {
            glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_STENCIL_TEXTURE_MODE, GL_DEPTH_COMPONENT);
        }
        glGenTextures(1, &hiz_);
        glBindTexture(GL_TEXTURE_2D, hiz_);
        glTexStorage2D(GL_TEXTURE_2D, levels_, GL_R32F, width, height);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, 0);
        const bool stencil = format == GL_DEPTH24_STENCIL8 || format == GL_DEPTH32F_STENCIL8;
        glBindFramebuffer(GL_FRAMEBUFFER, depth_fbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER,
                               stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                               GL_TEXTURE_2D, depth_tex_, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        captured_ = false;
    }

    void release_textures() {
        if (depth_tex_ != 0) {
            glDeleteTextures(1, &depth_tex_);
            depth_tex_ = 0;
        }
        if (hiz_ != 0) {
            glDeleteTextures(1, &hiz_);
            hiz_ = 0;
        }
    }

    GLuint reduce_ = 0;
    GLuint cull_ = 0;
    GLuint depth_fbo_ = 0;
    GLuint depth_tex_ = 0;
    GLuint hiz_ = 0;
    GLenum format_ = 0;
    int width_ = 0;
    int height_ = 0;
    int levels_ = 1;
    bool captured_ = false;
    bool captured_this_frame_ = false;
    bool valid_ = false;
    glm::mat4 frame_vp_{1.0f};
    glm::vec3 frame_pos_{0.0f};
    glm::vec3 frame_forward_{0.0f, 0.0f, -1.0f};
    int frame_width_ = 0;
    int frame_height_ = 0;
    glm::mat4 captured_vp_{1.0f};
    glm::vec3 captured_pos_{0.0f};
    glm::vec3 captured_forward_{0.0f, 0.0f, -1.0f};
};

} // namespace render
