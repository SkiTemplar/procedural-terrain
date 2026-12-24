#pragma once

// Pavimento de piedras de los suelos sin vegetación (Marte, llanos entre dunas):
// el viento se lleva el fino y deja gravilla y cantos medio enterrados,
// sobre un suelo con ondulación de decímetros. No cambia la geometría: solo
// lleva piedras de menos de un palmo, que a ras de suelo aún se leen con
// volumen; las mayores son modelos (veg/ejecta_blocks.h). Requiere value_noise(), rock_noise() y u_sun_dir.
#define PT_GLSL_STONY_GROUND R"glsl(
uniform float u_stony_ground; // 1 en los mundos con pavimento de piedras
const int kStoneSizes = 2;
const float kStoneCellM[kStoneSizes] = float[](0.13, 0.31);   // un canto por celda como mucho
const float kStoneChance[kStoneSizes] = float[](0.85, 0.60);  // fracción de celdas con canto
const float kStoneFarM = 90.0;
const float kStoneTilt = 0.55;     // inclinación del flanco del canto
const float kStoneShade = 0.62;    // luz que queda en la sombra del canto
const float kDuneletTilt = 0.10;   // ondulación del suelo entre cantos

// Canto de la celda de `p`: (inclinación xz, cubierta 0-1, tono propio).
vec4 stone_at(vec2 p, float cell, float chance, float footprint) {
    vec2 id = floor(p / cell);
    vec4 h = fract(sin(vec4(dot(id, vec2(127.1, 311.7)), dot(id, vec2(269.5, 183.3)),
                            dot(id, vec2(419.2, 371.9)), dot(id, vec2(83.7, 241.1)))) * 43758.5453);
    if (h.x > chance) return vec4(0.0);
    float size = h.x / chance;                      // muchos pequeños y pocos grandes
    float r = cell * mix(0.09, 0.25, size * size);
    vec2 d = p - (id + 0.5 + (h.yz - 0.5) * 0.36) * cell;
    float a = h.w * 6.2831853;
    vec2 q = vec2(cos(a) * d.x + sin(a) * d.y, (cos(a) * d.y - sin(a) * d.x) * 1.45) / r;
    // Contorno entre elipse y rombo, distinto en cada canto.
    float k = mix(length(q), 0.72 * (abs(q.x) + abs(q.y)), 0.25 + 0.5 * h.z);
    float edge = clamp(footprint / r, 0.08, 0.6);
    return vec4(d / r * k, 1.0 - smoothstep(1.0 - edge, 1.0 + edge, k), h.y);
}

// Gira `normal` y devuelve el factor de albedo. `amount` = fracción de suelo.
vec3 stony_ground(vec3 pos, float dist, float footprint, float amount, inout vec3 normal) {
    vec3 tone = vec3(1.0);
    float near = 1.0 - smoothstep(0.5 * kStoneFarM, kStoneFarM, dist);
    if (near * amount <= 0.01) return tone;
    vec2 p = pos.xz;
    vec2 tilt = vec2(0.0);
    float scale = 5.5;
    for (int i = 0; i < 3; ++i) {
        float fade = 1.0 - smoothstep(0.10, 0.35, footprint / scale);
        if (fade <= 0.0) break;
        vec4 n = rock_noise(vec3(p.x, 0.0, p.y) / scale + float(i) * 13.7);
        tilt -= fade * kDuneletTilt * n.yw;
        tone *= 1.0 + fade * 0.12 * (n.x - 0.5);
        scale *= 0.36;
    }
    // Los cantos se juntan en pedregales y dejan calvas de polvo.
    float field = smoothstep(0.25, 0.75, 0.6 * value_noise(p * 0.045) + 0.4 * value_noise(p * 0.19));
    vec2 to_sun = u_sun_dir.xz / max(u_sun_dir.y, 0.25);
    for (int i = 0; i < kStoneSizes; ++i) {
        float cell = kStoneCellM[i];
        float fade = 1.0 - smoothstep(0.05, 0.16, footprint / cell);
        if (fade <= 0.0) continue;
        float chance = kStoneChance[i] * mix(0.20, 1.0, field);
        vec4 s = stone_at(p, cell, chance, footprint);
        // La sombra cae del lado opuesto al sol: ¿hay un canto hacia el sol?
        float shade = stone_at(p + to_sun * (0.035 * cell), cell, chance, footprint).z;
        float body = fade * s.z;
        tone *= 1.0 - fade * (1.0 - kStoneShade) * shade * (1.0 - s.z);
        tone *= mix(vec3(1.0), vec3(0.74, 0.84, 1.00) * (0.72 + 0.55 * s.w), body);
        tilt = mix(tilt, s.xy * kStoneTilt, body);
    }
    float w = near * amount;
    normal = normalize(normal + w * vec3(tilt.x, 0.0, tilt.y));
    return mix(vec3(1.0), tone, w);
}
)glsl"
