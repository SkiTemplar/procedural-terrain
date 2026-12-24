#pragma once

// Suelo visto a pocos metros, entre las matas: tierra grumosa con sus huecos en
// sombra y, donde hay hierba, tallos viejos tumbados que tapan el suelo. La malla
// y el color por vértice no bajan del metro. Se apaga en cuanto un grumo cabe en
// un par de píxeles. Requiere turf_noise() y turf_amount().
#define PT_GLSL_SOIL_GRAIN R"glsl(
uniform float u_soil_grain; // 1 en los mundos con suelo y hierba
const float kSoilFarFootprintM = 0.055; // metros por píxel en que deja de verse
const int kClodSizes = 3;
const float kClodM[kClodSizes] = float[](0.38, 0.12, 0.037);
const float kClodTilt = 0.20;
const float kClodTone = 0.20;
const vec2 kThatchM = vec2(0.30, 0.028);   // largo y ancho de un tallo tumbado
const float kThatchWarpM = 0.9;            // cada cuánto cambian de rumbo
const float kThatchTone = 0.55;
const vec3 kThatchDry = vec3(1.20, 1.06, 0.92);
const vec3 kThatchGap = vec3(0.72, 0.70, 0.62);

// Tallos de una camada: ruido muy estirado en su rumbo. Entre 0 y 1.
float thatch_layer(vec2 p, vec2 along) {
    return turf_noise(vec2(dot(p, along) / kThatchM.x,
                           dot(p, vec2(-along.y, along.x)) / kThatchM.y)).x;
}
// Gira `normal` y devuelve el factor de albedo. `amount` = fracción de suelo.
vec3 soil_grain(vec3 albedo, vec3 pos, float footprint, float amount, inout vec3 normal) {
    vec2 p = pos.xz;
    float herb = turf_amount(albedo);
    vec2 slope = vec2(0.0);
    float height = 0.0;
    vec2 bend = vec2(0.0);
    for (int i = 0; i < kClodSizes; ++i) {
        float fade = 1.0 - smoothstep(0.10, 0.36, footprint / kClodM[i]);
        if (fade <= 0.0) break;
        float a = 0.7 + 1.1 * float(i);             // rejillas giradas entre sí
        mat2 turn = mat2(cos(a), sin(a), -sin(a), cos(a));
        vec3 n = turf_noise(turn * p / kClodM[i] + 11.3 * float(i) + bend);
        bend = 0.45 * n.yz;   // cada tamaño se deforma con el anterior: sin rejilla a la vista
        slope += fade * kClodTilt * (n.yz * turn);
        height += fade * (n.x - 0.5);
    }
    vec3 tone = vec3(1.0 + kClodTone * clamp(height, -0.9, 0.9));
    float stalks = herb * (1.0 - smoothstep(0.18, 0.60, footprint / kThatchM.y));
    if (stalks > 0.0) {
        float b = 6.2831853 * floor(turf_noise(p / kThatchWarpM).x * 6.0) / 6.0;
        float s = max(thatch_layer(p, vec2(cos(b), sin(b))),
                      thatch_layer(p + 5.7, vec2(cos(b + 1.3), sin(b + 1.3))));
        tone *= mix(vec3(1.0), mix(kThatchGap, kThatchDry, smoothstep(0.35, 0.85, s)),
                    stalks * kThatchTone);
    }
    normal = normalize(normal - amount * vec3(slope.x, 0.0, slope.y));
    return mix(vec3(1.0), tone, amount);
}
)glsl"
