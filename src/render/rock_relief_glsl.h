#pragma once

// Relieve fino de la roca: resaltes y huecos continuos a varias escalas, que la
// normal suavizada del terreno no conserva. No cambia la geometría: gira la
// normal y aclara resaltes. Sin crestas ni umbrales: cualquier contorno neto
// de un ruido se lee como un garabato dibujado sobre la ladera. Las dos escalas
// mayores siguen la línea de caída: el agua, los aludes y los desprendimientos
// labran canales ladera abajo. Isótropas, a media distancia se veían motas.
#define PT_GLSL_ROCK_RELIEF R"glsl(
const int kRockOctaves = 4;
const int kRockFineOctaves = 6;     // roca sin estratos: grano de ~3 cm de cerca
const float kRockScaleM = 38.0;    // resalte mayor; cada octava, 3.4 veces menor
const float kRockLacunarity = 3.4;
const float kRockSlope = 0.34;     // hondura del resalte relativa a su tamaño
const float kRockPixelRad = 0.0013; // ángulo de un píxel a 1080p
const int kRockFallOctaves = 2;     // escalas que siguen la línea de caída
const float kRockFallStretch = 0.13; // ancho entre largo de un canal
const float kRockFallWanderM = 22.0; // serpenteo del canal
const float kRockGrainTone = 0.33;   // contraste del grano fino en roca sin estratos
const float kRockFallTone = 0.34;    // canal oscuro (agua, líquenes), espolón claro
// Por debajo del metro la roca rompe en salientes y rincones irregulares: cada
// escala se deforma con la anterior. Solo se resuelve a pocos metros. Plegar el
// ruido para sacar aristas dibujaba gusanos a dos metros de la pared.
const int kRockBrokenFrom = 3;
const float kRockBrokenSlope = 0.46;
// Giro entre escalas: con las rejillas alineadas se veían cuadros.
const mat3 kRockTurn = mat3(0.36, 0.48, -0.80, -0.80, 0.60, 0.00, 0.48, 0.64, 0.60);
const float kRockBrokenLacunarity = 5.8; // tres escalas: 97, 17 y 3 cm
const float kRockCreviceTone = 0.42;   // el rincón guarda sombra, polvo y liquen
const float kRockSectorRad = 0.39269908; // 22,5°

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
vec3 rock_corner(vec3 i) {
    return fract(rock_hash(i) * vec3(1.0, 61.7, 389.3)) * 2.0 - 1.0;
}
// Ruido de gradiente 3D con su gradiente analítico, centrado en 0. El de valor
// tiene mesetas cuadradas que de cerca enseñan la rejilla.
vec4 rock_gradient_noise(vec3 x) {
    vec3 i = floor(x), f = fract(x);
    vec3 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec3 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    vec4 sum = vec4(0.0);
    for (int k = 0; k < 8; ++k) {
        vec3 o = vec3(k & 1, (k >> 1) & 1, k >> 2);
        vec3 g = rock_corner(i + o);
        vec3 w = mix(1.0 - u, u, o), dw = mix(-du, du, o);
        float v = dot(g, f - o);
        sum += vec4(v, g) * (w.x * w.y * w.z)
             + vec4(0.0, v * vec3(dw.x * w.y * w.z, w.x * dw.y * w.z, w.x * w.y * dw.z));
    }
    return sum;
}
// Canales de un sector de orientación: ruido estirado en el plano vertical que
// contiene la línea de caída. (valor, gradiente en el mundo por metro × escala).
vec4 rock_chute(vec3 pos, float wander, float scale, float sector) {
    float k = mod(sector, 8.0); // orientaciones opuestas comparten plano
    vec2 across = vec2(-sin(k * kRockSectorRad), cos(k * kRockSectorRad));
    vec4 n = rock_noise(vec3((dot(pos.xz, across) + wander) / scale,
                             pos.y * kRockFallStretch / scale, 7.31 * k + 0.5));
    return vec4(n.x, n.y * across.x, n.z * kRockFallStretch, n.y * across.y);
}
// Gira `normal` y devuelve el factor de albedo. `amount` = fracción de roca;
// `slope_n` = normal de la ladera, sin detalle; `chutes` = 0 en la roca que ya
// se dibuja por capas (mundos con estratos).
float rock_relief(vec3 pos, float dist, float amount, vec3 slope_n, bool chutes, inout vec3 normal) {
    // El agua y las caídas labran la pared a plomo: formas más altas que anchas.
    const vec3 stretch = vec3(1.0, 0.55, 1.0);
    vec3 grad = vec3(0.0);
    float height = 0.0;
    float scale = kRockScaleM;
    vec3 shift = vec3(0.0);
    float tone = 0.0;
    float sector = 0.0;
    float next = 0.0;
    float wander = 0.0;
    float crevice = 0.0;
    float broken = kRockBrokenSlope;
    mat3 turn = kRockTurn;
    if (chutes) {
        float s = atan(slope_n.z, slope_n.x) / kRockSectorRad + 8.0;
        sector = floor(s);
        next = smoothstep(0.2, 0.8, s - sector);
        wander = kRockFallWanderM * (rock_noise(pos / 90.0 + 5.0).x - 0.5);
    }
    int octaves = chutes ? kRockFineOctaves : kRockOctaves;
    // Tamaño de píxel, en periodos, entre el que una escala se apaga.
    vec2 limit = chutes ? vec2(0.14, 0.38) : vec2(0.08, 0.25);
    for (int i = 0; i < octaves; ++i) {
        float fade = 1.0 - smoothstep(limit.x, limit.y, dist * kRockPixelRad / scale);
        if (fade <= 0.0) break;
        if (chutes && i < kRockFallOctaves) {
            vec4 c = next < 1.0 ? (1.0 - next) * rock_chute(pos + shift, wander, scale, sector) : vec4(0.0);
            c += next > 0.0 ? next * rock_chute(pos + shift, wander, scale, sector + 1.0) : vec4(0.0);
            grad += fade * kRockSlope * c.yzw;
            tone += fade * (c.x - 0.5);
        } else if (chutes && i >= kRockBrokenFrom) {
            vec4 n = rock_gradient_noise(turn * (pos * stretch) / scale + shift);
            vec3 g = n.yzw * turn;
            grad += fade * broken * g * stretch;
            broken *= 0.80;
            crevice -= fade * n.x;
            shift += 0.12 * n.yzw;   // cada escala rompe sobre la anterior
            turn = kRockTurn * turn;
        } else {
            vec4 n = rock_noise(pos * stretch / scale + shift);
            grad += fade * kRockSlope * n.yzw * stretch;
            height += fade * (n.x - 0.5);
        }
        scale /= chutes && i >= kRockBrokenFrom ? kRockBrokenLacunarity : kRockLacunarity;
        shift += vec3(17.3, 5.1, 41.7);
    }
    grad -= normal * dot(grad, normal);
    normal = normalize(normal - amount * grad);
    return 1.0 + amount * ((chutes ? kRockGrainTone : 0.16) * clamp(height, -0.8, 0.8) + kRockFallTone * clamp(tone, -0.8, 0.8)
                           - kRockCreviceTone * clamp(crevice, -0.6, 0.6));
}
)glsl"
