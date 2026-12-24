#pragma once

#include "render/screen_ao_shaders.h"
#include "render/tonemap_glsl.h"
#include "render/valley_fog_shaders.h"

// Shaders del acabado de imagen (render/post_process.h): todos son un
// triángulo a pantalla completa.
namespace render {

constexpr const char* kPostVert = R"glsl(
#version 460 core
out vec2 v_uv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

// Resuelve el MSAA de la escena HDR y le aplica la oclusión ambiental y la bruma. Media ponderada por 1/(1 + máximo)
// (Karis 2013): promediar radiancia sin comprimir deja dentado el borde de una
// hoja oscura contra el cielo, porque una sola muestra brillante manda.
constexpr const char* kResolveFrag = R"glsl(
#version 460 core
layout(binding = 0) uniform sampler2DMS u_scene;
layout(binding = 1) uniform sampler2DMS u_depth;
layout(binding = 2) uniform sampler2D u_half_depth;
layout(binding = 3) uniform sampler2D u_fog;
layout(binding = 4) uniform sampler2D u_ao;
uniform int u_samples;
uniform int u_fog_enabled;
uniform int u_ao_enabled;
uniform vec2 u_depth_linear; // proj[2][2], proj[3][2]
out vec4 frag_color;
)glsl" PT_GLSL_HALF_UPSAMPLE R"glsl(
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 sum = vec4(0.0);
    for (int i = 0; i < u_samples; ++i) {
        vec3 c = texelFetch(u_scene, p, i).rgb;
        // Una sola muestra no finita acabaría en un bloque negro de cientos de
        // píxeles: el resplandor la reparte por toda la pirámide.
        if (any(isnan(c)) || any(isinf(c))) continue;
        c = max(c, vec3(0.0));
        float w = 1.0 / (1.0 + max(c.r, max(c.g, c.b)));
        sum += vec4(c * w, w);
    }
    vec3 color = sum.rgb / max(sum.a, 1e-4);
    if (u_fog_enabled != 0 || u_ao_enabled != 0) {
        float ndc = texelFetch(u_depth, p, 0).r * 2.0 - 1.0;
        float depth = u_depth_linear.y / min(ndc + u_depth_linear.x, -1e-7);
        if (u_ao_enabled != 0) {
            // Solo falta luz ambiente: lo que está a pleno sol se oscurece menos.
            float ao = sample_half(u_ao, u_half_depth, gl_FragCoord.xy, depth).r;
            float sunlit = smoothstep(0.25, 1.1, dot(color, vec3(0.2126, 0.7152, 0.0722)));
            color *= mix(ao, 1.0, 0.15 + 0.55 * sunlit);
        }
        if (u_fog_enabled != 0) {
            vec4 fog = sample_half(u_fog, u_half_depth, gl_FragCoord.xy, depth);
            color = color * fog.a + fog.rgb;
        }
    }
    frag_color = vec4(color, 1.0);
}
)glsl";

// Resplandor (Jimenez 2014): pirámide de reducciones con 13 lecturas y
// ampliaciones con filtro de tienda. La primera reducción deja pasar solo lo
// que supera el blanco de la escena, con rodilla suave, y pondera cada bloque
// por su brillo para que un reflejo de un píxel no centellee.
constexpr const char* kBloomDownFrag = R"glsl(
#version 460 core
in vec2 v_uv;
layout(binding = 0) uniform sampler2D u_src;
uniform vec2 u_texel;     // texel de la fuente
uniform int u_first;      // 1 = primera reducción
uniform vec2 u_threshold; // umbral y anchura de la rodilla
out vec4 frag_color;

vec3 tap(float x, float y) {
    return texture(u_src, v_uv + vec2(x, y) * u_texel).rgb;
}
vec4 weighted(vec3 c) {
    float w = 1.0 / (1.0 + max(c.r, max(c.g, c.b)));
    return vec4(c * w, w);
}
vec3 bright(vec3 c) {
    float peak = max(c.r, max(c.g, c.b));
    float knee = clamp(peak - u_threshold.x + u_threshold.y, 0.0, 2.0 * u_threshold.y);
    float over = max(knee * knee / (4.0 * u_threshold.y), peak - u_threshold.x);
    return c * over / max(peak, 1e-4);
}
void main() {
    vec3 a = tap(-2.0, 2.0), b = tap(0.0, 2.0), c = tap(2.0, 2.0);
    vec3 d = tap(-2.0, 0.0), e = tap(0.0, 0.0), f = tap(2.0, 0.0);
    vec3 g = tap(-2.0, -2.0), h = tap(0.0, -2.0), i = tap(2.0, -2.0);
    vec3 j = tap(-1.0, 1.0), k = tap(1.0, 1.0), l = tap(-1.0, -1.0), m = tap(1.0, -1.0);
    vec3 center = (j + k + l + m) * 0.25;
    vec3 tl = (a + b + d + e) * 0.25, tr = (b + c + e + f) * 0.25;
    vec3 bl = (d + e + g + h) * 0.25, br = (e + f + h + i) * 0.25;
    if (u_first != 0) {
        vec4 s = weighted(center) * 0.5
               + (weighted(tl) + weighted(tr) + weighted(bl) + weighted(br)) * 0.125;
        frag_color = vec4(bright(s.rgb / s.a), 1.0);
        return;
    }
    frag_color = vec4(center * 0.5 + (tl + tr + bl + br) * 0.125, 1.0);
}
)glsl";

constexpr const char* kBloomUpFrag = R"glsl(
#version 460 core
in vec2 v_uv;
layout(binding = 0) uniform sampler2D u_src;
uniform vec2 u_texel;
uniform float u_weight;
out vec4 frag_color;
void main() {
    vec3 sum = texture(u_src, v_uv).rgb * 4.0;
    for (int i = -1; i <= 1; i += 2) {
        sum += texture(u_src, v_uv + vec2(float(i), 0.0) * u_texel).rgb * 2.0;
        sum += texture(u_src, v_uv + vec2(0.0, float(i)) * u_texel).rgb * 2.0;
        sum += texture(u_src, v_uv + vec2(float(i), 1.0) * u_texel).rgb;
        sum += texture(u_src, v_uv + vec2(float(i), -1.0) * u_texel).rgb;
    }
    frag_color = vec4(sum * (u_weight / 16.0), 1.0);
}
)glsl";

// Último pase: suma el resplandor y aplica la curva tonal y la gradación. El
// tramado de medio nivel evita bandas en el degradado del cielo.
constexpr const char* kFinalFrag = R"glsl(
#version 460 core
in vec2 v_uv;
layout(binding = 0) uniform sampler2D u_scene;
layout(binding = 1) uniform sampler2D u_bloom;
uniform float u_bloom_strength;
uniform float u_exposure;
out vec4 frag_color;
)glsl" PT_GLSL_TONEMAP R"glsl(
void main() {
    vec3 c = texelFetch(u_scene, ivec2(gl_FragCoord.xy), 0).rgb;
    if (u_bloom_strength > 0.0) {
        c += texture(u_bloom, v_uv).rgb * u_bloom_strength;
    }
    float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    frag_color = vec4(grade(aces(c * u_exposure)) + (dither - 0.5) / 255.0, 1.0);
}
)glsl";

} // namespace render
