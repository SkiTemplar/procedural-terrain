#pragma once

// Suelo de bosque visto de cerca: hojarasca sobre humus. La cantidad sale de
// la cobertura de copa que hay encima (canal a del dosel, el mismo campo que
// siembra los árboles) y de lo poco verde que sea el suelo del bioma: donde
// cierra la hierba no se ve la hoja caída. Requiere hash01_int y value_noise.
#define PT_GLSL_FOREST_FLOOR R"glsl(
const float kLitterFullCover = 1.1;            // capas de copa con suelo tapado
const vec2 kLitterFadeM = vec2(14.0, 46.0);    // el dibujo de hojas se funde
const vec3 kLitterMean = vec3(0.250, 0.175, 0.095);

// Azar por hoja con hash entero: a miles de metros las celdas pasan de 10^4 y
// un hash de coma flotante se repetía en cuadrícula.
float leaf_hash(vec2 cell, int salt) {
    return hash01_int(ivec2(cell) + salt * ivec2(1031, 2053));
}

// Una capa de hojas sueltas de `size` metros: una por celda, girada al azar,
// con silueta de ojiva y nervio. Devuelve color y opacidad.
vec4 leaf_layer(vec2 p, float size, float density, int seed) {
    vec2 q = p / size;
    q.x += 7.0 * leaf_hash(vec2(floor(q.y), 0.0), seed); // filas desfasadas: sin retícula
    vec2 cell = floor(q);
    float pick = leaf_hash(cell, seed + 1);
    if (pick > density) return vec4(0.0);
    float turn = 6.2831853 * leaf_hash(cell, seed + 2);
    vec2 jitter = vec2(leaf_hash(cell, seed + 3), leaf_hash(cell, seed + 4)) - 0.5;
    vec2 d = q - cell - 0.5 - 0.30 * jitter;
    d = mat2(cos(turn), -sin(turn), sin(turn), cos(turn)) * d;
    float along = d.x / 0.42;
    float half_width = 0.19 * (1.0 - along * along) * (1.0 - 0.35 * along);
    if (abs(along) >= 1.0 || abs(d.y) > half_width) return vec4(0.0);
    // De la hoja recién caída (ocre, rojiza, alguna verde) a la descompuesta.
    float tone = leaf_hash(cell, seed + 5);
    vec3 c = tone < 0.45 ? vec3(0.26, 0.17, 0.08)
           : tone < 0.70 ? vec3(0.40, 0.25, 0.09)
           : tone < 0.86 ? vec3(0.34, 0.14, 0.06)
           : tone < 0.95 ? vec3(0.46, 0.36, 0.13)
                         : vec3(0.18, 0.27, 0.08);
    float crease = d.y > 0.0 ? 1.12 : 0.86; // dos mitades plegadas por el nervio
    return vec4(c * crease * (0.85 + 0.30 * pick / density), 1.0);
}

vec3 forest_floor(vec3 albedo, vec3 world, float cover, float up, float dist) {
    float green = (albedo.g - max(albedo.r, albedo.b)) / max(albedo.g, 1e-3);
    float amount = smoothstep(0.25, kLitterFullCover, cover) * smoothstep(0.62, 0.85, up)
                 * (1.0 - smoothstep(0.16, 0.42, green));
    if (amount <= 0.0) return albedo;
    // Manchas de humus desnudo y de hojarasca espesa (~3 m).
    float heap = 0.55 + 0.45 * value_noise(world.xz * 0.33);
    vec3 humus = mix(albedo, kLitterMean, 0.55 * heap);
    vec3 far_floor = mix(albedo, kLitterMean, 0.72 * heap);
    float detail = 1.0 - smoothstep(kLitterFadeM.x, kLitterFadeM.y, dist);
    vec3 floor_color = far_floor;
    if (detail > 0.0) {
        vec3 near_floor = humus * 0.95;
        vec4 small_leaf = leaf_layer(world.xz + 3.1, 0.17, 0.62 * heap + 0.20, 20);
        near_floor = mix(near_floor, small_leaf.rgb * 0.88, small_leaf.a);
        vec4 leaf = leaf_layer(world.zx, 0.31, 0.70 * heap + 0.12, 40);
        near_floor = mix(near_floor, leaf.rgb, leaf.a);
        floor_color = mix(far_floor, near_floor, detail);
    }
    return mix(albedo, floor_color, amount);
}
)glsl"
