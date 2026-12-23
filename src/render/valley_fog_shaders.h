#pragma once

#include "render/atmosphere_glsl.h"
#include "render/shadow_shaders.h"

// Bruma baja (terrain/valley_fog.h) a media resolución: profundidad reducida,
// integral de la bruma por píxel y ampliación guiada por la profundidad.
namespace render {

// Profundidad de vista (m) a media resolución. El mismo píxel de cada bloque
// de 2x2: la oclusión deriva la normal de vecinos a paso constante.
constexpr const char* kHalfDepthFrag = R"glsl(
#version 460 core
layout(binding = 0) uniform sampler2DMS u_depth;
uniform vec2 u_depth_linear; // proj[2][2], proj[3][2]
out float view_depth;
void main() {
    ivec2 h = ivec2(gl_FragCoord.xy);
    ivec2 p = min(h * 2, textureSize(u_depth) - 1);
    float ndc = texelFetch(u_depth, p, 0).r * 2.0 - 1.0;
    view_depth = u_depth_linear.y / min(ndc + u_depth_linear.x, -1e-7);
}
)glsl";

// Densidad exponencial sobre la cota del fondo, con la integral de cada tramo
// en forma cerrada: una capa de pocos metros vista desde lejos no se pierde
// entre dos muestras. Las gotas reparten la luz que les llega de todo el cielo:
// su radiancia es la del horizonte en la misma dirección, así que la bruma
// lejana se funde con él sin costura.
constexpr const char* kValleyFogFrag = R"glsl(
#version 460 core
in vec2 v_uv;
layout(binding = 0) uniform sampler2D u_view_depth;
layout(binding = 1) uniform sampler2D u_fog_field; // r = cota del fondo, g = humedad
uniform vec3 u_camera_pos;
uniform mat4 u_inv_vp; // sin traslación
uniform float u_domain_half;
uniform float u_ground_fog; // extinción (1/m) en el fondo con humedad 1
uniform int u_veil;         // 1 = la bruma vela lo que tiene detrás
uniform int u_sun_rays;     // 1 = las sombras del sol cortan la bruma cercana
out vec4 frag_color; // rgb = luz dispersada, a = transmitancia
)glsl" PT_GLSL_SHADOW_COMMON PT_GLSL_SKY_COMMON R"glsl(
const int kSteps = 12;
const float kMaxDist = 20000.0; // plano lejano: la llanura exterior también se vela
const float kLayerM = 32.0; // altura de escala de la capa

// Rayos de sol: visibilidad del sol a lo largo de los primeros metros.
const int kRaySteps = 20;
const float kRayDist = 260.0;
const float kRayGain = 5.0; // realce del haz donde alternan sol y sombra
const float kShade = 0.35;   // luz difusa que queda en la bruma a la sombra

float phase_droplet(float mu) {
    const float g = 0.6;
    return 0.0795775 * (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5);
}
float sun_visible(vec3 p, float view_depth) {
    if (u_csm_enabled == 0) return 1.0;
    int c = 0;
    while (c < 3 && view_depth > u_csm_split[c]) ++c;
    vec3 uvz = (u_csm_vp[c] * vec4(p, 1.0)).xyz * 0.5 + 0.5;
    return textureGrad(u_csm_map, vec4(uvz.xy, float(c), uvz.z - u_csm_bias[c]), vec2(0.0), vec2(0.0));
}
// Media de exp(-max(h, 0) / H) en un tramo que va de la altura h0 a la h1.
float layer_mean(float h0, float h1) {
    float a = min(h0, h1) / kLayerM, b = max(h0, h1) / kLayerM;
    if (b - a < 1e-3) return exp(-max(a, 0.0));
    float below = max(min(b, 0.0) - a, 0.0);
    return (below + exp(-max(a, 0.0)) - exp(-max(b, 0.0))) / (b - a);
}
void main() {
    vec4 far_point = u_inv_vp * vec4(v_uv * 2.0 - 1.0, 1.0, 1.0);
    vec3 dir = normalize(far_point.xyz / far_point.w);
    float dist = texture(u_view_depth, v_uv).r / max(dot(dir, u_cam_forward), 1e-3);
    dist = min(dist, kMaxDist);
    float tau = 0.0;
    float t0 = 0.0;
    for (int i = 1; i <= kSteps; ++i) {
        float s = float(i) / float(kSteps);
        float t1 = dist * s * s;
        vec2 mid = u_camera_pos.xz + dir.xz * (0.5 * (t0 + t1));
        vec2 field = textureLod(u_fog_field, mid / (2.0 * u_domain_half) + 0.5, 0.0).rg;
        tau += field.g * (t1 - t0) * layer_mean(u_camera_pos.y + dir.y * t0 - field.r,
                                                u_camera_pos.y + dir.y * t1 - field.r);
        t0 = t1;
    }
    float trans = exp(-u_ground_fog * tau * float(u_veil));
    vec3 light = kExposure * sky_color(normalize(vec3(dir.x, 0.03, dir.z)));
    vec3 scattered = light * (1.0 - trans);
    if (u_sun_rays != 0) {
        float reach = min(dist, kRayDist);
        float dt = reach / float(kRaySteps);
        ivec2 px = ivec2(gl_FragCoord.xy) & 3;
        float jitter = (float((px.x * 4 + px.y) * 7 & 15) + 0.5) / 16.0;
        float along = dot(dir, u_cam_forward);
        float lit = 0.0, all = 0.0;
        for (int i = 0; i < kRaySteps; ++i) {
            float t = (float(i) + jitter) * dt;
            vec3 p = u_camera_pos + dir * t;
            vec2 field = textureLod(u_fog_field, p.xz / (2.0 * u_domain_half) + 0.5, 0.0).rg;
            float dens = field.g * exp(-max(p.y - field.r, 0.0) / kLayerM);
            // Fundido del final del tramo: sin escalón a la distancia de corte.
            dens *= 1.0 - smoothstep(0.6, 1.0, t / kRayDist);
            all += dens;
            lit += dens * sun_visible(p, t * along);
        }
        float shaded = 1.0 - exp(-u_ground_fog * (all - lit) * dt);
        float beam = 1.0 - exp(-u_ground_fog * lit * dt);
        vec3 sun = kSunIrradiance * kExposure * sun_transmittance(u_camera_pos.y)
                 * phase_droplet(dot(dir, u_sun_dir));
        scattered = max(scattered - light * shaded * (1.0 - kShade) * float(u_veil), vec3(0.0))
                  + sun * beam * kRayGain * (1.0 - lit / max(all, 1e-6));
    }
    frag_color = vec4(scattered, u_veil != 0 ? trans : 1.0);
}
)glsl";

// Lectura de un buffer de media resolución guiada por la profundidad: el velo
// de un fondo lejano no se cuela en la silueta de una hoja cercana.
#define PT_GLSL_HALF_UPSAMPLE R"glsl(
vec4 sample_half(sampler2D src, sampler2D half_depth, vec2 full_px, float depth) {
    ivec2 size = textureSize(half_depth, 0);
    vec2 p = full_px * 0.5 - 0.5;
    ivec2 base = ivec2(floor(p));
    vec2 f = p - vec2(base);
    vec4 sum = vec4(0.0);
    float total = 0.0;
    for (int i = 0; i < 4; ++i) {
        ivec2 o = ivec2(i & 1, i >> 1);
        ivec2 q = clamp(base + o, ivec2(0), size - 1);
        vec2 b = mix(1.0 - f, f, vec2(o));
        float dz = abs(texelFetch(half_depth, q, 0).r - depth) / max(depth, 1e-3);
        float w = (b.x * b.y + 1e-3) / (1e-3 + dz * dz * 100.0);
        sum += texelFetch(src, q, 0) * w;
        total += w;
    }
    return sum / total;
}
)glsl"

} // namespace render
