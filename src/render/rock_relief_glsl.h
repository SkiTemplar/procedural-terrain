#pragma once

// Relieve fino de la roca: resaltes y huecos continuos a cuatro escalas, que la
// normal suavizada del terreno no conserva. No cambia la geometría: gira la
// normal y aclara resaltes. Sin crestas ni umbrales: cualquier contorno neto
// de un ruido se lee como un garabato dibujado sobre la ladera.
#define PT_GLSL_ROCK_RELIEF R"glsl(
const int kRockOctaves = 4;
const float kRockScaleM = 38.0;    // resalte mayor; cada octava, 3.4 veces menor
const float kRockLacunarity = 3.4;
const float kRockSlope = 0.34;     // hondura del resalte relativa a su tamaño
const float kRockPixelRad = 0.0013; // ángulo de un píxel a 1080p

float rock_hash(vec3 p) {
    p = fract(p * vec3(0.1031, 0.1030, 0.0973));
    p += dot(p, p.yxz + 33.33);
    return fract((p.x + p.y) * p.z);
}
// Ruido de valor 3D con su gradiente analítico: (valor, d/dx, d/dy, d/dz).
vec4 rock_noise(vec3 x) {
    vec3 i = floor(x), f = fract(x);
    vec3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec3 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    float a = rock_hash(i), b = rock_hash(i + vec3(1, 0, 0));
    float c = rock_hash(i + vec3(0, 1, 0)), d = rock_hash(i + vec3(1, 1, 0));
    float e = rock_hash(i + vec3(0, 0, 1)), f1 = rock_hash(i + vec3(1, 0, 1));
    float g = rock_hash(i + vec3(0, 1, 1)), h = rock_hash(i + vec3(1, 1, 1));
    float k1 = b - a, k2 = c - a, k3 = e - a;
    float k4 = a - b - c + d, k5 = a - c - e + g, k6 = a - b - e + f1;
    float k7 = -a + b + c - d + e - f1 - g + h;
    return vec4(a + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z
                    + k6 * u.z * u.x + k7 * u.x * u.y * u.z,
                du * vec3(k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z,
                          k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
                          k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y));
}
// Gira `normal` y devuelve el factor de albedo. `amount` = fracción de roca.
float rock_relief(vec3 pos, float dist, float amount, inout vec3 normal) {
    // El agua y las caídas labran la pared a plomo: formas más altas que anchas.
    const vec3 stretch = vec3(1.0, 0.55, 1.0);
    vec3 grad = vec3(0.0);
    float height = 0.0;
    float scale = kRockScaleM;
    vec3 shift = vec3(0.0);
    for (int i = 0; i < kRockOctaves; ++i) {
        float fade = 1.0 - smoothstep(0.08, 0.25, dist * kRockPixelRad / scale);
        if (fade <= 0.0) break;
        vec4 n = rock_noise(pos * stretch / scale + shift);
        grad += fade * kRockSlope * n.yzw * stretch;
        height += fade * (n.x - 0.5);
        scale /= kRockLacunarity;
        shift += vec3(17.3, 5.1, 41.7);
    }
    grad -= normal * dot(grad, normal);
    normal = normalize(normal - amount * grad);
    return 1.0 + amount * 0.30 * clamp(height, -0.8, 0.8);
}
)glsl"
