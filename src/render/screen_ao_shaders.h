#pragma once

// Oclusión ambiental en espacio de pantalla y filtro que comparte con los
// rayos de sol. Todo a media resolución, sobre la profundidad de vista de
// render/valley_fog_shaders.h.
namespace render {

// Oclusión por horizonte de hemisferio (Alchemy AO, McGuire 2011): cada
// lectura aporta según cuánto sobresale del plano tangente y se apaga con la
// distancia. La normal sale de la propia profundidad, por el lado más
// continuo de cada eje, para no inventar un plano en las siluetas.
constexpr const char* kScreenAoFrag = R"glsl(
#version 460 core
layout(binding = 0) uniform sampler2D u_view_depth;
uniform vec2 u_tan_half; // tangente del semiángulo de visión (x, y)
uniform vec2 u_full_size; // píxeles de la escena
out float ao;
const int kSamples = 10;
const float kRadiusM = 2.2;     // hueco entre copas, pie de tronco, grieta
const float kMaxRadiusPx = 56.0;
const float kFadeStartM = 220.0;
const float kFadeEndM = 420.0;

float depth_at(ivec2 p) {
    return texelFetch(u_view_depth, clamp(p, ivec2(0), textureSize(u_view_depth, 0) - 1), 0).r;
}
// Posición del píxel de pantalla del que salió la profundidad (kHalfDepthFrag),
// no la del centro de su bloque de 2x2.
vec3 view_pos(ivec2 p, float d) {
    vec2 px = min(vec2(p * 2), u_full_size - 1.0);
    vec2 ndc = (px + 0.5) / u_full_size * 2.0 - 1.0;
    return vec3(ndc * u_tan_half * d, -d);
}
vec3 flattest(vec3 a, vec3 b) {
    return abs(a.z) < abs(b.z) ? a : b;
}
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    float d = depth_at(p);
    if (d > kFadeEndM) {
        ao = 1.0;
        return;
    }
    vec3 c = view_pos(p, d);
    ivec2 ex = ivec2(1, 0), ey = ivec2(0, 1);
    vec3 dx = flattest(view_pos(p + ex, depth_at(p + ex)) - c, c - view_pos(p - ex, depth_at(p - ex)));
    vec3 dy = flattest(view_pos(p + ey, depth_at(p + ey)) - c, c - view_pos(p - ey, depth_at(p - ey)));
    vec3 n = normalize(cross(dx, dy));
    float half_h = 0.5 * float(textureSize(u_view_depth, 0).y);
    float radius = min(kRadiusM / (u_tan_half.y * d) * half_h, kMaxRadiusPx);
    // Giro de la espiral en mosaico de 4x4: el filtro de 4x4 lo cancela entero.
    float turn = float((p.x & 3) * 4 + (p.y & 3)) * (6.2831853 / 16.0) * 7.0;
    float sum = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        float s = (float(i) + 0.5) / float(kSamples);
        float a = turn + float(i) * 2.399963;
        ivec2 q = p + ivec2(round(vec2(cos(a), sin(a)) * max(s * radius, 1.0)));
        vec3 v = view_pos(q, depth_at(q)) - c;
        float dist2 = dot(v, v);
        float reach = max(1.0 - dist2 / (kRadiusM * kRadiusM * 1.6), 0.0);
        sum += max(dot(v, n) - 0.0015 * d - 0.03, 0.0) / (dist2 + 0.05) * reach;
    }
    float open = clamp(1.0 - sum * 1.3 * kRadiusM / float(kSamples), 0.3, 1.0);
    ao = mix(open, 1.0, smoothstep(kFadeStartM, kFadeEndM, d));
}
)glsl";

// Media de 4x4 guiada por la profundidad: borra el mosaico de giros de la
// oclusión y el tramado de los rayos sin cruzar siluetas. La profundidad se
// compara con la del plano que pasa por el píxel (1/z es lineal en pantalla):
// con un umbral fijo, el suelo visto a ras se salía de él de una fila a la
// siguiente, el mosaico no se cancelaba y quedaba un halo punteado.
constexpr const char* kHalfBlurFrag = R"glsl(
#version 460 core
layout(binding = 0) uniform sampler2D u_src;
layout(binding = 1) uniform sampler2D u_view_depth;
out vec4 frag_color;
float inv_depth(ivec2 p) {
    ivec2 top = textureSize(u_view_depth, 0) - 1;
    return 1.0 / max(texelFetch(u_view_depth, clamp(p, ivec2(0), top), 0).r, 1e-3);
}
float flattest(float a, float b) {
    return abs(a) < abs(b) ? a : b;
}
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 top = textureSize(u_view_depth, 0) - 1;
    float inv = inv_depth(p);
    vec2 slope = vec2(
        flattest(inv_depth(p + ivec2(1, 0)) - inv, inv - inv_depth(p - ivec2(1, 0))),
        flattest(inv_depth(p + ivec2(0, 1)) - inv, inv - inv_depth(p - ivec2(0, 1))));
    vec4 sum = vec4(0.0);
    float total = 0.0;
    for (int y = -2; y < 2; ++y) {
        for (int x = -2; x < 2; ++x) {
            ivec2 q = clamp(p + ivec2(x, y), ivec2(0), top);
            float plane = inv + dot(slope, vec2(q - p));
            float dz = abs(inv_depth(q) - plane) / inv;
            float w = 1.0 / (1e-3 + dz * dz * 100.0);
            sum += texelFetch(u_src, q, 0) * w;
            total += w;
        }
    }
    frag_color = sum / total;
}
)glsl";

} // namespace render
