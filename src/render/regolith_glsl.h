#pragma once

// Suelo lunar a ras: el bombardeo de micrometeoritos lo deja picado de
// cráteres de todos los tamaños, casi todos viejos y borrados, con grano fino.
// La malla resuelve hasta unos metros; esto sigue la
// misma ley por debajo. No cambia la geometría: gira la normal y varía el
// albedo. Requiere rock_noise().
#define PT_GLSL_REGOLITH R"glsl(
const int kCraterletSizes = 4;
const float kCraterletCellM[kCraterletSizes] = float[](8.8, 2.9, 0.98, 0.32);
const float kCraterletChance = 0.95;
const float kCraterletWall = 0.68;  // pendiente de la pared de uno reciente
const float kCraterletRim = 0.20;
// Hasta dónde llega el labio deformado, en radios: 1.6 / (1 − 0.33). Con el
// radio máximo cabe justo en la celda y no se corta en su borde.
const float kCraterletReach = 2.38;
const float kCraterletMaxR = 0.21;
const int kGrainOctaves = 3;
const float kGrainM = 0.55;
const float kGrainTilt = 0.085;

// Pendiente (xz) del microcráter de la celda de `p`.
vec2 craterlet(vec2 p, float cell, float salt) {
    vec2 id = floor(p / cell);
    vec4 h = fract(sin(vec4(dot(id, vec2(127.1, 311.7)), dot(id, vec2(269.5, 183.3)),
                            dot(id, vec2(419.2, 371.9)), dot(id, vec2(83.7, 241.1))) + salt) * 43758.5453);
    // El suelo removido hace poco tiene menos cráteres: van a rodales.
    vec2 w = id * cell * 0.21 + salt;
    float chance = kCraterletChance * (0.62 + 0.38 * sin(w.x + 1.7 * sin(0.73 * w.y))
                                                   * sin(w.y + 1.3 * sin(0.61 * w.x)));
    if (h.x > chance) return vec2(0.0);
    float size = h.x / chance;
    float r = mix(0.057, kCraterletMaxR, size * size);           // en celdas: muchos pequeños
    vec2 d = p / cell - id - 0.5 - (h.yz - 0.5) * (1.0 - 2.0 * kCraterletReach * r);
    float t = length(d) / r;
    if (t >= kCraterletReach) return vec2(0.0);
    // Contorno propio: alargado por el impacto oblicuo y mellado por un lado.
    vec2 dir = d / max(t * r, 1e-4);
    vec2 skew = fract(h.zw * vec2(17.3, 29.1)) - 0.5;
    t *= 1.0 + 0.30 * dot(vec2(dir.x * dir.x - dir.y * dir.y, 2.0 * dir.x * dir.y), skew)
             + 0.16 * dot(dir, skew.yx);
    if (t >= 1.6) return vec2(0.0);
    // La edad borra antes el labio que el cuenco: los viejos son solo un hoyo.
    float fresh = mix(0.16, 1.0, h.w * h.w * sqrt(h.w));
    float wall = kCraterletWall * mix(t, t * t * t, fresh);
    float apron = -kCraterletRim * sqrt(fresh) * (1.6 - t) / 0.6;
    float soft = mix(0.45, 0.20, fresh);
    return dir * fresh * mix(wall, apron, smoothstep(1.0 - soft, 1.0 + soft, t));
}
// Gira `normal` y devuelve el factor de albedo. `footprint` = metros por píxel.
float regolith(vec3 pos, float footprint, inout vec3 normal) {
    vec2 p = pos.xz;
    vec2 slope = vec2(0.0);
    float tone = 1.0;
    for (int i = 0; i < kCraterletSizes; ++i) {
        float cell = kCraterletCellM[i];
        float fade = 1.0 - smoothstep(0.03, 0.10, footprint / cell);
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
