#pragma once

// Suelo lunar a ras: el bombardeo de micrometeoritos lo deja picado de
// cráteres de todos los tamaños, casi todos viejos y borrados, con grano fino.
// La malla resuelve hasta unos metros; esto sigue la
// misma ley por debajo. No cambia la geometría: gira la normal y varía el
// albedo. Requiere rock_noise().
#define PT_GLSL_REGOLITH R"glsl(
const int kCraterletSizes = 4;
const float kCraterletCellM[kCraterletSizes] = float[](6.3, 2.1, 0.70, 0.23);
const float kCraterletChance = 0.46;
const float kCraterletWall = 0.52;  // pendiente de la pared de uno reciente
const float kCraterletRim = 0.15;
const int kGrainOctaves = 3;
const float kGrainM = 0.55;
const float kGrainTilt = 0.085;

// Pendiente (xz) del microcráter de la celda de `p`.
vec2 craterlet(vec2 p, float cell, float salt) {
    vec2 id = floor(p / cell);
    vec4 h = fract(sin(vec4(dot(id, vec2(127.1, 311.7)), dot(id, vec2(269.5, 183.3)),
                            dot(id, vec2(419.2, 371.9)), dot(id, vec2(83.7, 241.1))) + salt) * 43758.5453);
    if (h.x > kCraterletChance) return vec2(0.0);
    float size = h.x / kCraterletChance;
    float r = mix(0.08, 0.30, size * size);           // en celdas: muchos pequeños
    vec2 d = p / cell - id - 0.5 - (h.yz - 0.5) * (1.0 - 3.2 * r);
    float t = length(d) / r;
    if (t >= 1.6) return vec2(0.0);
    float fresh = mix(0.18, 1.0, h.w * h.w * h.w);    // casi todos, degradados
    float wall = kCraterletWall * t * t;              // fondo llano, pared tendida
    float apron = -kCraterletRim * (1.6 - t) / 0.6;
    float soft = mix(0.45, 0.24, fresh);
    return d / max(t * r, 1e-4) * fresh * mix(wall, apron, smoothstep(1.0 - soft, 1.0 + soft, t));
}
// Gira `normal` y devuelve el factor de albedo. `footprint` = metros por píxel.
float regolith(vec3 pos, float footprint, inout vec3 normal) {
    vec2 p = pos.xz;
    vec2 slope = vec2(0.0);
    float tone = 1.0;
    for (int i = 0; i < kCraterletSizes; ++i) {
        float cell = kCraterletCellM[i];
        float fade = 1.0 - smoothstep(0.04, 0.14, footprint / cell);
        if (fade <= 0.0) break;
        float a = 0.9 * float(i) + 0.4;               // rejillas giradas entre sí
        mat2 turn = mat2(cos(a), sin(a), -sin(a), cos(a));
        slope += fade * (craterlet(turn * p, cell, 7.3 * float(i)) * turn);
    }
    float scale = kGrainM;
    for (int i = 0; i < kGrainOctaves; ++i) {
        float fade = 1.0 - smoothstep(0.12, 0.40, footprint / scale);
        if (fade <= 0.0) break;
        vec4 n = rock_noise(vec3(p.x, 0.0, p.y) / scale + 13.7 * float(i));
        slope += fade * kGrainTilt * n.yw;
        tone *= 1.0 + fade * 0.14 * (n.x - 0.5);
        scale *= 0.31;
    }
    normal = normalize(normal - vec3(slope.x, 0.0, slope.y));
    return tone;
}
)glsl"
