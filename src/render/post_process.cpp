#include "render/post_process.h"

#include "render/post_shaders.h"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace render {

namespace {

constexpr int kBloomLevels = 6;
constexpr int kBloomMinSize = 8;
// Radiancia expuesta desde la que algo resplandece y anchura de la rodilla. El
// blanco difuso al sol ronda 1.1: hojas y arena quedan fuera; sol, brillos del
// agua y nieve de cara al sol, dentro.
constexpr float kBloomThreshold = 1.25f;
constexpr float kBloomKnee = 0.35f;
constexpr float kBloomStrength = 0.14f;
// Peso de cada nivel sobre el siguiente más fino al ampliar.
constexpr float kBloomSpread = 0.85f;
// Extinción de la bruma baja en el fondo de un valle saturado (1/m): 700 m de
// visibilidad meteorológica, neblina y no niebla cerrada.
constexpr float kGroundFogDensity = 3.9f / 700.0f * 0.4f;

// Coeficientes para pasar la profundidad del búfer a metros de vista.
glm::vec2 depth_linear(const glm::mat4& proj) {
    return {proj[2][2], proj[3][2]};
}

void bind_texture(GLuint unit, GLenum target, GLuint texture) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(target, texture);
    glActiveTexture(GL_TEXTURE0);
}

void require_complete(const char* what) {
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        throw std::runtime_error(std::string("framebuffer del acabado incompleto: ") + what);
    }
}

} // namespace

PostProcess::PostProcess()
    : resolve_(kPostVert, kResolveFrag),
      bloom_down_(kPostVert, kBloomDownFrag),
      bloom_up_(kPostVert, kBloomUpFrag),
      final_(kPostVert, kFinalFrag),
      half_depth_shader_(kPostVert, kHalfDepthFrag),
      fog_shader_(kPostVert, kValleyFogFrag),
      ao_shader_(kPostVert, kScreenAoFrag),
      half_blur_(kPostVert, kHalfBlurFrag) {
    glGenVertexArrays(1, &vao_);
}

PostProcess::~PostProcess() {
    release();
    glDeleteVertexArrays(1, &vao_);
}

PostProcess::Target PostProcess::make_target(int width, int height, GLenum format) {
    Target t;
    t.width = std::max(width, 1);
    t.height = std::max(height, 1);
    glGenTextures(1, &t.texture);
    glBindTexture(GL_TEXTURE_2D, t.texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, format, t.width, t.height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.texture, 0);
    require_complete("destino intermedio");
    return t;
}

void PostProcess::release(Target& target) {
    glDeleteFramebuffers(1, &target.fbo);
    glDeleteTextures(1, &target.texture);
    target = {};
}

void PostProcess::release() {
    glDeleteFramebuffers(1, &scene_fbo_);
    glDeleteTextures(1, &scene_color_);
    glDeleteTextures(1, &scene_depth_);
    scene_fbo_ = scene_color_ = scene_depth_ = 0;
    release(hdr_);
    release(half_depth_);
    release(fog_);
    release(fog_raw_);
    release(ao_);
    release(ao_raw_);
    for (Target& t : bloom_) {
        release(t);
    }
    bloom_.clear();
}

void PostProcess::resize(int width, int height, int samples) {
    if (width == width_ && height == height_ && samples == samples_) {
        return;
    }
    release();
    width_ = width;
    height_ = height;
    samples_ = samples;

    const auto attach = [&](GLuint& texture, GLenum format, GLenum attachment) {
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, texture);
        glTexStorage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, samples, format, width, height,
                                  GL_TRUE);
        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D_MULTISAMPLE, texture, 0);
    };
    glGenFramebuffers(1, &scene_fbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo_);
    attach(scene_color_, GL_RGBA16F, GL_COLOR_ATTACHMENT0);
    attach(scene_depth_, GL_DEPTH_COMPONENT24, GL_DEPTH_ATTACHMENT);
    require_complete("escena HDR");

    hdr_ = make_target(width, height, GL_RGBA16F);
    half_depth_ = make_target((width + 1) / 2, (height + 1) / 2, GL_R32F);
    fog_ = make_target(half_depth_.width, half_depth_.height, GL_RGBA16F);
    fog_raw_ = make_target(half_depth_.width, half_depth_.height, GL_RGBA16F);
    ao_ = make_target(half_depth_.width, half_depth_.height, GL_R8);
    ao_raw_ = make_target(half_depth_.width, half_depth_.height, GL_R8);
    int w = width / 2;
    int h = height / 2;
    for (int i = 0; i < kBloomLevels && std::min(w, h) >= kBloomMinSize; ++i) {
        bloom_.push_back(make_target(w, h, GL_R11F_G11F_B10F));
        w /= 2;
        h /= 2;
    }
}

void PostProcess::begin_scene() {
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &output_fbo_);
    glGetIntegerv(GL_VIEWPORT, output_viewport_);
    GLint samples = 0;
    glGetIntegerv(GL_SAMPLES, &samples);
    // Ventana minimizada: tamaño nulo.
    resize(std::max(output_viewport_[2], 1), std::max(output_viewport_[3], 1),
           std::max(samples, 1));
    glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo_);
    glViewport(0, 0, width_, height_);
}

void PostProcess::draw_to(const Target& target) const {
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, target.width, target.height);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

// Deja en bloom_[0] el resplandor acumulado de todos los niveles.
void PostProcess::render_bloom() const {
    bloom_down_.use();
    bloom_down_.set_vec2("u_threshold", {kBloomThreshold, kBloomKnee});
    const Target* src = &hdr_;
    for (const Target& dst : bloom_) {
        bloom_down_.set_int("u_first", src == &hdr_ ? 1 : 0);
        bloom_down_.set_vec2("u_texel", {1.0f / static_cast<float>(src->width),
                                         1.0f / static_cast<float>(src->height)});
        bind_texture(0, GL_TEXTURE_2D, src->texture);
        draw_to(dst);
        src = &dst;
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    bloom_up_.use();
    bloom_up_.set_float("u_weight", kBloomSpread);
    for (std::size_t i = bloom_.size(); i-- > 1;) {
        bloom_up_.set_vec2("u_texel", {1.0f / static_cast<float>(bloom_[i].width),
                                       1.0f / static_cast<float>(bloom_[i].height)});
        bind_texture(0, GL_TEXTURE_2D, bloom_[i].texture);
        draw_to(bloom_[i - 1]);
    }
    glDisable(GL_BLEND);
}

void PostProcess::render_half_depth(const FinishView& view) const {
    half_depth_shader_.use();
    half_depth_shader_.set_vec2("u_depth_linear", depth_linear(view.proj));
    bind_texture(0, GL_TEXTURE_2D_MULTISAMPLE, scene_depth_);
    draw_to(half_depth_);
}

void PostProcess::blur_half(const Target& src, const Target& dst) const {
    half_blur_.use();
    bind_texture(0, GL_TEXTURE_2D, src.texture);
    bind_texture(1, GL_TEXTURE_2D, half_depth_.texture);
    draw_to(dst);
}

void PostProcess::render_ambient_occlusion(const FinishView& view) const {
    ao_shader_.use();
    ao_shader_.set_vec2("u_tan_half", {1.0f / view.proj[0][0], 1.0f / view.proj[1][1]});
    ao_shader_.set_vec2("u_full_size",
                        {static_cast<float>(width_), static_cast<float>(height_)});
    bind_texture(0, GL_TEXTURE_2D, half_depth_.texture);
    draw_to(ao_raw_);
    blur_half(ao_raw_, ao_);
}

// Deja en fog_ la luz y la transmitancia de la bruma, a media resolución. Los
// rayos llevan tramado y pasan por el filtro; la bruma sola es ya lisa.
void PostProcess::render_ground_fog(const FinishSettings& settings,
                                    const FinishView& view) const {
    fog_shader_.use();
    view.set_sky(fog_shader_);
    view.set_shadows(fog_shader_);
    fog_shader_.set_int("u_veil", settings.ground_fog ? 1 : 0);
    fog_shader_.set_int("u_sun_rays", settings.sun_rays ? 1 : 0);
    fog_shader_.set_vec3("u_camera_pos", view.camera_pos);
    fog_shader_.set_mat4("u_inv_vp",
                         glm::inverse(view.proj * glm::mat4(glm::mat3(view.view))));
    fog_shader_.set_float("u_domain_half", view.domain_half_m);
    fog_shader_.set_float("u_ground_fog", kGroundFogDensity * view.ground_fog);
    bind_texture(0, GL_TEXTURE_2D, half_depth_.texture);
    bind_texture(1, GL_TEXTURE_2D, view.fog_field);
    draw_to(settings.sun_rays ? fog_raw_ : fog_);
    if (settings.sun_rays) {
        blur_half(fog_raw_, fog_);
    }
}

void PostProcess::finish(const FinishSettings& settings, const FinishView& view) {
    glDisable(GL_DEPTH_TEST);
    glBindVertexArray(vao_);

    // Los rayos necesitan un medio que los haga visibles: sin campo de bruma
    // (Luna, Marte) no hay ninguno.
    const bool fog = (settings.ground_fog || settings.sun_rays) && view.fog_field != 0
                  && view.ground_fog > 0.0f;
    if (fog || settings.ambient_occlusion) {
        render_half_depth(view);
    }
    if (settings.ambient_occlusion) {
        render_ambient_occlusion(view);
    }
    if (fog) {
        render_ground_fog(settings, view);
    }

    resolve_.use();
    resolve_.set_int("u_samples", samples_);
    resolve_.set_int("u_fog_enabled", fog ? 1 : 0);
    resolve_.set_int("u_ao_enabled", settings.ambient_occlusion ? 1 : 0);
    resolve_.set_vec2("u_depth_linear", depth_linear(view.proj));
    bind_texture(1, GL_TEXTURE_2D_MULTISAMPLE, scene_depth_);
    bind_texture(2, GL_TEXTURE_2D, half_depth_.texture);
    bind_texture(3, GL_TEXTURE_2D, fog_.texture);
    bind_texture(4, GL_TEXTURE_2D, ao_.texture);
    bind_texture(0, GL_TEXTURE_2D_MULTISAMPLE, scene_color_);
    draw_to(hdr_);

    const bool bloom = settings.bloom && !bloom_.empty();
    if (bloom) {
        render_bloom();
    }

    final_.use();
    final_.set_float("u_bloom_strength", bloom ? kBloomStrength : 0.0f);
    const ColorGrade grade = settings.grade ? view.grade : ColorGrade{};
    final_.set_float("u_exposure", grade.exposure);
    final_.set_float("u_grade_saturation", grade.saturation);
    final_.set_float("u_grade_contrast", grade.contrast);
    final_.set_vec3("u_grade_shadow_tint", grade.shadow_tint);
    final_.set_vec3("u_grade_highlight_tint", grade.highlight_tint);
    bind_texture(0, GL_TEXTURE_2D, hdr_.texture);
    bind_texture(1, GL_TEXTURE_2D, bloom ? bloom_.front().texture : 0);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(output_fbo_));
    glViewport(output_viewport_[0], output_viewport_[1], output_viewport_[2],
               output_viewport_[3]);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    bind_texture(4, GL_TEXTURE_2D, 0);
    bind_texture(3, GL_TEXTURE_2D, 0);
    bind_texture(2, GL_TEXTURE_2D, 0);
    bind_texture(1, GL_TEXTURE_2D, 0);
    bind_texture(1, GL_TEXTURE_2D_MULTISAMPLE, 0);
    bind_texture(0, GL_TEXTURE_2D_MULTISAMPLE, 0);
    bind_texture(0, GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}

} // namespace render
