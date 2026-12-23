#pragma once

#include "render/terrain_shader_constants.h"

// Sombras del sol en tiempo real (CSM, 4 cascadas). Bloque GLSL de recepción
// que comparten el fragment de terreno/vegetación y el del césped, y los
// shaders del pase de profundidad.

// Unidad fija del sampler de sombras (layout(binding)): alejada de las de
// detalle (1-4) y del fondo marino (0).
#define PT_SHADOW_MAP_UNIT 7
#define PT_SHADOW_CASCADES 4
#define PT_CSM_SMALL_KERNEL_FROM 2

namespace render {

// Recepción. Requiere `uniform vec3 u_camera_pos;` declarado antes.
// - Cascada por profundidad de vista; en el último 15 % de cada una se funde
//   con la siguiente (y la última con "al sol"): sin costuras visibles.
// - Normal offset (Holbein 2011): el punto de consulta se separa de la
//   superficie a lo largo de la normal geométrica una fracción del texel de su
//   cascada, más un pequeño sesgo de profundidad. Ambos escalan con el texel,
//   así que el acné desaparece en todas las cascadas sin despegar la sombra
//   (peter-panning) más de ~1 texel.
// - PCF 3x3 de lecturas con comparación hardware: cada lectura ya es un PCF
//   bilineal 2x2, el conjunto es un filtro de 4x4 texeles con caída suave.
//   Desde la cascada PT_CSM_SMALL_KERNEL_FROM (a más de ~400 m, texel de
//   medio metro o más), 2x2 lecturas (filtro de 3x3 texeles): de lejos el
//   píxel ya abarca varios texeles y la diferencia no se ve (<= 2 niveles de
//   luminancia media por bloques de 32 px), pero las 9 lecturas dispersas
//   costaban ~10 ms en una vista aérea con el dosel llenando la pantalla.
//   textureGrad con gradiente nulo: válido dentro de ramas no uniformes.
#define PT_GLSL_SHADOW_COMMON R"glsl(
uniform int u_csm_enabled;
uniform vec3 u_cam_forward;
uniform mat4 u_csm_vp[)glsl" PT_GLSL_STR(PT_SHADOW_CASCADES) R"glsl(];
uniform float u_csm_split[)glsl" PT_GLSL_STR(PT_SHADOW_CASCADES) R"glsl(];  // fin de cada cascada (m de vista)
uniform float u_csm_offset[)glsl" PT_GLSL_STR(PT_SHADOW_CASCADES) R"glsl(]; // normal offset (m)
uniform float u_csm_bias[)glsl" PT_GLSL_STR(PT_SHADOW_CASCADES) R"glsl(];   // sesgo de profundidad [0,1]
layout(binding = )glsl" PT_GLSL_STR(PT_SHADOW_MAP_UNIT) R"glsl() uniform sampler2DArrayShadow u_csm_map;

float csm_pcf(int c, vec3 p, vec3 n) {
    vec4 ls = u_csm_vp[c] * vec4(p + n * u_csm_offset[c], 1.0);
    vec3 uvz = ls.xyz * 0.5 + 0.5; // ortográfica: w = 1
    float texel = 1.0 / float(textureSize(u_csm_map, 0).x);
    float ref = uvz.z - u_csm_bias[c];
    if (c >= )glsl" PT_GLSL_STR(PT_CSM_SMALL_KERNEL_FROM) R"glsl() {
        float sum = 0.0;
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 2; ++x) {
                vec2 uv = uvz.xy + (vec2(float(x), float(y)) - 0.5) * texel;
                sum += textureGrad(u_csm_map, vec4(uv, float(c), ref), vec2(0.0), vec2(0.0));
            }
        }
        return sum * 0.25;
    }
    float sum = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 uv = uvz.xy + vec2(float(x), float(y)) * texel;
            sum += textureGrad(u_csm_map, vec4(uv, float(c), ref), vec2(0.0), vec2(0.0));
        }
    }
    return sum * (1.0 / 9.0);
}

// Visibilidad del sol en [0,1] (1 = al sol). Fuera de la última cascada
// devuelve 1: el llamador la combina con la sombra precomputada.
float csm_visibility(vec3 p, vec3 n) {
    if (u_csm_enabled == 0) return 1.0;
    float depth = dot(p - u_camera_pos, u_cam_forward);
    int c = 0;
    while (c < )glsl" PT_GLSL_STR(PT_SHADOW_CASCADES) R"glsl( && depth > u_csm_split[c]) ++c;
    if (c >= )glsl" PT_GLSL_STR(PT_SHADOW_CASCADES) R"glsl() return 1.0;
    float start = (c == 0) ? 0.0 : u_csm_split[c - 1];
    float fade = smoothstep(0.85, 1.0, (depth - start) / (u_csm_split[c] - start));
    float vis = csm_pcf(c, p, n);
    if (fade > 0.0) {
        float next = (c + 1 < )glsl" PT_GLSL_STR(PT_SHADOW_CASCADES) R"glsl() ? csm_pcf(c + 1, p, n) : 1.0;
        vis = mix(vis, next, fade);
    }
    return vis;
}
)glsl"

// Profundidad previa del terreno con la cámara: misma expresión que
// kTerrainVert (invariant), para que su color pase luego con GL_LEQUAL.
constexpr const char* kDepthTerrainVert = R"glsl(
#version 460 core
layout (location = 0) in vec3 a_pos;
uniform mat4 u_view;
uniform mat4 u_proj;
invariant gl_Position;
void main() {
    gl_Position = u_proj * u_view * vec4(a_pos, 1.0);
}
)glsl";

// Pase de profundidad: solo posición en el espacio del sol, sin fragment útil.
constexpr const char* kShadowTerrainVert = R"glsl(
#version 460 core
layout (location = 0) in vec3 a_pos;
uniform mat4 u_light_vp;
void main() {
    gl_Position = u_light_vp * vec4(a_pos, 1.0);
}
)glsl";

// Desvanecido lejano de la vegetación, común a kVegVert y kShadowVegVert (la
// sombra se va con su árbol). Cada instancia encoge en un tramo corto propio,
// repartido al azar por la franja: el bosque dibujado se aclara árbol a árbol
// sobre el dosel pintado, sin un borde que se vea desde el aire. Requiere
// u_camera_pos declarado antes.
#define PT_GLSL_VEG_FAR_FADE R"glsl(
uniform float u_veg_fade_start;
uniform float u_veg_fade_end;
const float kVegFadeSpan = 0.2; // tramo de cada instancia, en fracción de la franja
float veg_far_fade(vec3 root) {
    float d = length(root - u_camera_pos);
    float x = (d - u_veg_fade_start) / (u_veg_fade_end - u_veg_fade_start);
    if (x <= 0.0) return 1.0;
    float own = fract(sin(dot(floor(root.xz * 4.0), vec2(0.129898, 0.78233))) * 43758.5453);
    return 1.0 - smoothstep(0.0, kVegFadeSpan, x - own * (1.0 - kVegFadeSpan));
}
)glsl"

// Desvanecido del sotobosque (matas, helechos, arbustos), común a kVegVert y
// kShadowVegVert. Sus instancias van al final del buffer (índice >=
// u_understory_first). Bajo dosel cerrado (capas de copa del dosel lejano en
// la instancia >= 1.2) encogen entre u_under_fade.x y .y metros de la cámara:
// de lejos las tapan las copas. Desde cualquier sitio encogen entre .z y .w
// (por debajo del píxel). Distancia 3D: desde el aire también cuenta.
// Requiere u_camera_pos declarado antes.
#define PT_GLSL_UNDERSTORY_FADE R"glsl(
layout(binding = )glsl" PT_GLSL_STR(PT_CANOPY_UNIT) R"glsl() uniform sampler2D u_canopy;
uniform float u_terrain_half;
uniform int u_understory_first;
uniform vec4 u_under_fade;
float understory_fade(vec3 p) {
    if (gl_BaseInstance + gl_InstanceID < u_understory_first) return 1.0;
    float d = length(p - u_camera_pos);
    float cover = textureLod(u_canopy, p.xz / (2.0 * u_terrain_half) + 0.5, 0.0).a;
    float closed = smoothstep(1.0, 1.2, cover) * smoothstep(u_under_fade.x, u_under_fade.y, d);
    return (1.0 - closed) * (1.0 - smoothstep(u_under_fade.z, u_under_fade.w, d));
}
)glsl"

// Mecido por el viento, común a kVegVert y kShadowVegVert (la sombra se mueve
// con su árbol). El fuste flecta como una ménsula (desplazamiento ∝ h² en la
// parte baja, casi lineal arriba) con rachas que recorren el bosque; la punta
// de ramas y hojas, lejos del eje, añade un temblor corto. `local` es el
// vértice ya escalado y girado, relativo a la base de la planta.
#define PT_GLSL_VEG_WIND R"glsl(
uniform float u_time;
uniform vec2 u_veg_wind; // dirección hacia la que sopla (unitaria; 0 = calma)
vec3 wind_sway(vec3 local, vec3 root) {
    float h = max(local.y, 0.0);
    float travel = dot(root.xz, u_veg_wind);
    float gust = 0.5 + 0.5 * sin(u_time * 0.55 - travel * 0.021 + root.z * 0.004);
    float sway = sin(u_time * (1.9 - 0.05 * min(h, 18.0)) - travel * 0.11 + root.x * 0.37);
    float bend = 0.0032 * h * h / (1.0 + 0.10 * h) * (0.35 + 0.65 * gust) * (0.6 + 0.6 * sway);
    float reach = min(length(local.xz), 1.5);
    float flutter = 0.016 * reach * min(h, 2.0) * (0.3 + 0.7 * gust)
                  * sin(u_time * 4.3 + local.x * 1.7 + local.z * 2.3 + root.x);
    return vec3(u_veg_wind.x * bend, flutter, u_veg_wind.y * bend);
}
)glsl"

// Misma transformación por instancia que kVegVert (giro Y + escala + viento +
// traslación).
constexpr const char* kShadowVegVert = R"glsl(
#version 460 core
layout (location = 0) in vec3 a_pos;
layout (location = 2) in vec4 i_pos_scale; // xyz posición, w escala
layout (location = 3) in vec4 i_tint_yaw;  // rgb tinte, w giro (rad)
uniform mat4 u_light_vp;
uniform vec3 u_camera_pos;
)glsl" PT_GLSL_VEG_FAR_FADE PT_GLSL_UNDERSTORY_FADE PT_GLSL_VEG_WIND R"glsl(
void main() {
    float c = cos(i_tint_yaw.w);
    float s = sin(i_tint_yaw.w);
    float fade = veg_far_fade(i_pos_scale.xyz) * understory_fade(i_pos_scale.xyz);
    vec3 p = a_pos * (i_pos_scale.w * fade);
    p = vec3(c * p.x - s * p.z, p.y, s * p.x + c * p.z);
    p += wind_sway(p, i_pos_scale.xyz) + i_pos_scale.xyz;
    gl_Position = u_light_vp * vec4(p, 1.0);
}
)glsl";

constexpr const char* kShadowFrag = R"glsl(
#version 460 core
void main() {}
)glsl";

} // namespace render
