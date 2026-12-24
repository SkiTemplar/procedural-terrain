#pragma once

// Shaders del agua (mar, ríos y lagos). Se incluye SOLO desde
// render/terrain_shaders.h, que define PT_GLSL_SKY_COMMON (cielo analítico +
// niebla) antes de incluirlo: el agua funde con la misma niebla que el resto.
#ifndef PT_GLSL_SKY_COMMON
#error "water_shaders.h se incluye desde render/terrain_shaders.h"
#endif

#include "render/sea_glsl.h"

namespace render {

// Vértice del agua. Tres mallas: el plano del mar (u_is_sea = 1), la lámina
// de lavado sobre la playa (2, build_shore_sheet) y la malla interior de
// ríos y lagos (0), que lleva su calado y su corriente por vértice y la
// normal suave de su lámina en a_color. Ninguna ondula por vértice: el
// oleaje es de normal por píxel (el plano del mar tiene vértices cada 625 m,
// y una cota de vértice movía la línea de agua sin relación con el lavado).
constexpr const char* kWaterVert = R"glsl(
#version 460 core
layout (location = 0) in vec3 a_pos;
layout (location = 1) in vec3 a_color;  // (n.x, desvío lateral al eje, n.z) de la lámina
layout (location = 2) in vec3 a_normal; // ríos: (v.x m/s, calado m, v.z m/s)
layout (location = 3) in vec2 a_light;  // x = whitewater (0/0.5/1), y = semiancho de cinta

uniform mat4 u_view;
uniform mat4 u_proj;
uniform vec3 u_camera_pos;
uniform int u_is_sea;      // 1 = plano del mar, 2 = lavado, 0 = ríos/lagos
uniform float u_sea_level; // m

out vec3 v_world_pos;
out vec3 v_surf_n; // normal suave de la lámina (sin olas)
out vec3 v_river;  // (velocidad.x, calado, velocidad.z) interpolado
out float v_ww;    // whitewater interpolado
out float v_remanso; // 1 = lámina de río a cota de mar (estuario)
out float v_lateral; // desvío con signo al eje suavizado del río (m)
out float v_half;    // semiancho de la cinta (m); 0 = lámina entera

void main() {
    vec3 p = a_pos;
    // REMANSO DEL ESTUARIO: la lámina interior a cota de mar toma el oleaje
    // del mar en el fragment shader para que la costura no se lea.
    v_remanso = u_is_sea == 0 ? 1.0 - smoothstep(0.05, 0.5, a_pos.y - u_sea_level) : 0.0;
    v_world_pos = p;
    v_surf_n = vec3(a_color.x, sqrt(max(1.0 - a_color.x * a_color.x - a_color.z * a_color.z,
                                        0.0)), a_color.z);
    v_lateral = u_is_sea == 0 ? a_color.y : 0.0;
    v_half = u_is_sea == 0 ? a_light.y : 0.0;
    v_river = a_normal;
    v_ww = a_light.x;
    // A distancia la faceta del terreno (10-40 m) puentea el cauce, más
    // estrecho que ella, y la cinta del río solo asomaba a trozos (rosario de
    // puntos blancos). La lámina interior se dibuja adelantada hacia la
    // cámara un 1.2 % de la distancia (sesgo de profundidad, la posición que
    // sombrea sigue siendo la real): el cauce se lee continuo. Solo se
    // adelantan los vértices con calado: los de orilla (enterrados bajo el
    // talud) se quedan, o el quad entero de la celda asomaba y el cauce se
    // dibujaba como una escalera de rombos alineada con la rejilla.
    // La lámina de lavado va pegada al heightfield y el terreno visible es su
    // LOD facetado (con el relieve fino del DetailSampler de cerca): se
    // adelanta 0.3 m + 0.6 % de la distancia para quedar siempre encima.
    vec3 to_cam = u_camera_pos - p;
    float cam_d = length(to_cam);
    float pull = 0.0;
    if (u_is_sea == 0) {
        pull = smoothstep(150.0, 600.0, cam_d) * 0.012 * cam_d
             * smoothstep(0.05, 0.40, a_normal.y);
    } else if (u_is_sea == 2) {
        pull = 0.3 + 0.006 * cam_d;
    }
    gl_Position = u_proj * u_view * vec4(p + to_cam * (pull / max(cam_d, 1e-3)), 1.0);
}
)glsl";

// Fragmento del agua: óptica física de una lámina con fondo.
//  - Superficie: Fresnel de Schlick (F0 = 0.02, n = 1.333) entre el reflejo
//    del cielo analítico y la luz que sale del agua; destello solar GGX cuya
//    rugosidad recoge la varianza de pendiente de las olas no resueltas.
//  - Volumen: Beer-Lambert por canal con el CALADO REAL y el camino refractado
//    (bajada del sol + subida hacia la cámara), más la luz retrodispersada por
//    la columna (reflectancia de columna infinita R∞ ≈ 0.33·b_b/(a + b_b)).
//  - Fondo: el terreno ya pintado detrás. Mezcla de doble fuente
//    (GL_ONE, GL_SRC1_COLOR): destino·T por canal + radiancia añadida, así la
//    arena somera se ve turquesa y el agua honda es opaca, sin alpha de plástico.
constexpr const char* kWaterFrag = R"glsl(
#version 460 core
in vec3 v_world_pos;
in vec3 v_surf_n;
in vec3 v_river;
in float v_ww;
in float v_remanso;
in float v_lateral;
in float v_half;

uniform vec3 u_camera_pos;
uniform int u_is_sea;        // 1 = plano del mar, 0 = malla de ríos/lagos
uniform sampler2D u_seabed;  // r = calado bajo el mar (m), g = energía oleaje
uniform sampler2D u_sea_clip; // 1 = la lámina de río/lago cubre el quad (NEAREST)
layout(binding = )glsl" PT_GLSL_STR(PT_CANOPY_UNIT) R"glsl() uniform sampler2D u_canopy; // rgb = follaje, a = capas de copa
uniform float u_domain_half; // semiancho del heightfield (m)
uniform float u_time;
uniform vec3 u_wave_dir;     // xz = dirección de VIAJE del oleaje dominante
uniform float u_wind_focus;  // 0 = mar isótropo, 1 = todo del viento dominante
uniform float u_wave_hmax;     // H_s del mar abierto (m), terrain::kOpenSeaWaveHeightM
uniform float u_breaker_index; // γ de rotura por fondo, terrain::kBreakerIndex
uniform float u_sea_level;     // m

// Doble fuente: frag_color = radiancia que añade el agua, frag_trans =
// transmitancia por canal de lo que hay detrás (lecho ya pintado).
layout (location = 0, index = 0) out vec4 frag_color;
layout (location = 0, index = 1) out vec4 frag_trans;
)glsl" PT_GLSL_SKY_COMMON PT_GLSL_CLOUDS R"glsl(
float w_hash12(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float w_vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = w_hash12(i);
    float b = w_hash12(i + vec2(1.0, 0.0));
    float c = w_hash12(i + vec2(0.0, 1.0));
    float d = w_hash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Hash de los cuatro nudos de una celda, enteros en [0, 288], por permutación
// polinómica (34x² + 10x) mod 289 (Gustavson y McEwan 2022): exacto en float32
// con cualquier índice de celda. w_hash12 pierde los bits de fract() lejos del
// origen (a 5 km y con celdas de 0.3 m da unos pocos valores repetidos y el
// rizado sale en damero): el ruido de celda pequeña usa este. Orden de los
// nudos: (0,0), (1,0), (0,1), (1,1). Se repite cada 289 celdas.
vec4 w_mod289(vec4 x) {
    return x - floor(x * (1.0 / 289.0)) * 289.0;
}
vec4 w_corner_hash(vec2 cell) {
    vec4 c = w_mod289(vec4(cell, cell + 1.0));
    vec4 h = (34.0 * c.xzxz + 10.0) * c.xzxz;
    h.xy = h.xy - floor(h.xy * (1.0 / 289.0)) * 289.0;
    h = h.xyxy + c.yyww;
    return w_mod289((34.0 * h + 10.0) * h);
}

// Gradiente analítico (d/dx, d/dz) de un ruido de gradiente. La derivada del
// ruido de valor se anula en todas las líneas de la retícula y el destello del
// sol la enseñaba como bloques rectangulares; aquí el gradiente de cada nudo
// es aleatorio y la pendiente no tiene ceros alineados.
vec2 w_gnoise_grad(vec2 p) {
    vec2 i = floor(p);
    vec2 f = p - i;
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec2 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    vec4 h = w_corner_hash(i) * (1.0 / 41.0);
    vec4 gx = fract(h) * 2.0 - 1.0;                        // 41 niveles
    vec4 gz = (floor(h) + 0.5) * (1.0 / 3.5) - 1.0;        // 7 niveles
    // Contribución de cada nudo: gradiente · desplazamiento.
    vec4 n = gx * vec4(f.x, f.x - 1.0, f.x, f.x - 1.0)
           + gz * vec4(f.y, f.y, f.y - 1.0, f.y - 1.0);
    vec4 w = vec4((1.0 - u.x) * (1.0 - u.y), u.x * (1.0 - u.y),
                  (1.0 - u.x) * u.y, u.x * u.y);
    return vec2(dot(gx, w) + du.x * mix(n.y - n.x, n.w - n.z, u.y),
                dot(gz, w) + du.y * mix(n.z - n.x, n.w - n.y, u.x));
}

// Pendiente del rizado (dos octavas, ~0.8 m y ~0.3 m), cada una girada un
// ángulo distinto para que sus retículas no coincidan entre sí ni con los ejes
// del mundo. kRippleRms iguala la pendiente eficaz a la del ruido de valor
// con la que se ajustaron las amplitudes (0.385 / 0.510).
const mat2 kRippleRot1 = mat2(0.8290, 0.5592, -0.5592, 0.8290);  // 34°
const mat2 kRippleRot2 = mat2(0.2924, -0.9563, 0.9563, 0.2924);  // -73°
const float kRippleRms = 0.755;
vec2 ripple_slope(vec2 p) {
    vec2 n1 = w_gnoise_grad(kRippleRot1 * p * 1.3) * kRippleRot1;
    vec2 n2 = w_gnoise_grad(kRippleRot2 * p * 3.1 + vec2(17.3, -9.1)) * kRippleRot2;
    return kRippleRms * (n1 * (1.3 * 0.030) + n2 * (3.1 * 0.012));
}

// FLOW MAP de dos fases (Vlachos 2010): el patrón se desplaza con la
// corriente −v·φ·T y dos capas desfasadas medio periodo se cruzan con peso
// |1 − 2φ0|, de modo que cada capa se reinicia cuando su peso es nulo. El
// desplazamiento por ciclo se acota a kMaxCycleShift (por encima de 2 m/s el
// gradiente lateral de velocidad cizallaba el patrón); la física completa
// sigue en la rugosidad y en la espuma, que dependen de la velocidad real.
const float kFlowPeriod = 1.0;    // s
const float kMaxCycleShift = 2.0; // m por ciclo
vec2 flow_advection(vec2 vel) {
    float shift = length(vel) * kFlowPeriod;
    return shift > kMaxCycleShift ? vel * (kMaxCycleShift / shift) : vel;
}
vec3 flow_phases(vec2 pos) {
    // Desfase espacial lento: los reinicios no laten en sincronía.
    float t = u_time / kFlowPeriod + w_vnoise(pos * 0.04);
    float ph0 = fract(t);
    return vec3(ph0, fract(t + 0.5), abs(1.0 - 2.0 * ph0));
}

// Superficie microfacetada: normal resuelta + α² de GGX (rugosidad al
// cuadrado) con la varianza de pendiente que el píxel no resuelve.
struct WaterSurf {
    vec3 n;
    float alpha2;
};

// Rugosidad del rizado capilar no resuelto (α de GGX) en mar y lagos.
const float kMicroAlpha = 0.07;

// Peso de la nube reflejada en el mar: el oleaje la rompe en manchas.
const float kSeaCloudRefl = 0.12;
// Ríos y lagos (iter. 10): la nube reflejada entera era una mancha blanca
// borrosa sobre la lámina facetada; queda un reflejo tenue.
const float kInlandCloudRefl = 0.35;
)glsl" PT_GLSL_SEA R"glsl(
// Lámina interior: normal suave de la malla + rizado. Ríos: rizado advectado
// por la corriente real (flow map), más picado cuanto más rápida. Lagos y
// remansos quietos: rizado de viento. El remanso del estuario hereda el
// oleaje del mar para que la costura entre las dos mallas no se lea.
// Estilo cartoon (feedback 2026-10-30): el rizado es continuo por píxel, sin
// la retícula triangular de la iter. 10 (el reflejo se partía en triángulos).
// kInlandRippleM solo fija la escala a la que el rizado deja de resolverse.
const float kInlandRippleM = 1.4;

WaterSurf inland_surface(vec2 xz, vec2 wd, float footprint) {
    vec3 n = normalize(v_surf_n);
    vec2 vel = v_river.xz;
    float speed = length(vel);
    float wr = smoothstep(2.0, 6.0, kInlandRippleM / footprint); // rizado resuelto
    vec2 c = xz;
    vec2 slope;
    float rough = mix(0.45, 1.0, smoothstep(0.2, 2.0, speed));
    if (speed > 0.02) {
        vec3 ph = flow_phases(c);
        vec2 adv = flow_advection(vel);
        vec2 s0 = ripple_slope(c - adv * (ph.x * kFlowPeriod));
        vec2 s1 = ripple_slope(c - adv * (ph.y * kFlowPeriod) + vec2(31.7, 12.9));
        slope = mix(s0, s1, ph.z) * rough;
    } else {
        slope = ripple_slope(c * 0.7 - wd * (u_time * 0.5)) * 0.5;
    }
    n = normalize(n + vec3(-slope.x, 0.0, -slope.y) * wr);
    float alpha = mix(0.04, 0.14, rough) + 0.04 * (1.0 - wr);
    WaterSurf s = WaterSurf(n, alpha * alpha);
    if (v_remanso > 0.0) {
        WaterSurf sea = sea_waves(xz, wd, 0.6);
        s.n = normalize(mix(s.n, sea.n, v_remanso));
        s.alpha2 = mix(s.alpha2, sea.alpha2, v_remanso);
    }
    return s;
}
)glsl" R"glsl(
vec2 domain_uv() {
    return clamp((v_world_pos.xz + vec2(u_domain_half)) / (2.0 * u_domain_half), 0.0, 1.0);
}

// Fondo del mar en el píxel: (calado con signo, energía de oleaje, τ). Descarta
// donde la lámina interior cubre el quad: el mar no se mete en el cauce (en el
// remanso enrasa con el mar y es la única superficie). El recorte se encoge
// kSeaClipMargin para que las dos mallas solapen en vez de dejar grietas de
// un píxel. Fuera del heightfield el CLAMP devuelve el fondo del perímetro,
// que en una isla es abisal. En un recorte de costa el perímetro puede ser
// tierra o un fondo somero: más allá del borde el mar es siempre mar abierto,
// sin orilla que rompa.
// fw_depth es el ancho en calado de un píxel, medido en la textura ANTES de
// poner el fondo de mar abierto: el salto del perímetro (~75 m) a 200 m entre
// dos píxeles vecinos se leía como una orilla y pintaba una línea de espuma a
// trazos sobre el borde del dominio.
vec3 sea_bottom(out float fw_depth) {
    vec2 uv = (v_world_pos.xz + vec2(u_domain_half)) / (2.0 * u_domain_half);
    const float kSeaClipMargin = 0.05; // m
    float e = kSeaClipMargin / (2.0 * u_domain_half);
    float clip = min(min(texture(u_sea_clip, uv + vec2(e, e)).r,
                         texture(u_sea_clip, uv + vec2(-e, e)).r),
                     min(texture(u_sea_clip, uv + vec2(e, -e)).r,
                         texture(u_sea_clip, uv + vec2(-e, -e)).r));
    vec3 bottom = texture(u_seabed, clamp(uv, 0.0, 1.0)).rgb;
    fw_depth = fwidth(bottom.r);
    if (clip > 0.5) {
        discard;
    }
    vec2 beyond = max(-uv, uv - 1.0);
    const float kOpenSeaDepthM = 200.0;
    if (max(beyond.x, beyond.y) > 0.0) {
        if (beyond_is_land(v_world_pos.xz)) {
            discard; // la tierra continúa por ese borde del recorte
        }
        if (bottom.r < kOpenSeaDepthM) {
            bottom = vec3(kOpenSeaDepthM, 0.0, u_travel_cap);
        }
    }
    return bottom;
}

// Coeficientes ópticos (1/m) a ~650/550/450 nm. Absorción del agua pura
// (Pope y Fry 1997); los ríos y lagos suman materia orgánica disuelta, que
// absorbe en azul (agua verdosa). Dispersión total b (extinción) y
// retrodispersión b_b de partículas: el mar costero es claro, el río turbio.
const vec3 kSigmaA = vec3(0.45, 0.065, 0.02);
const vec3 kCdomA = vec3(0.01, 0.04, 0.13);
const float kWaterIor = 1.333;
// Rugosidad mínima del destello en el mar (α ≈ 0.12): por debajo, las olas
// resueltas de cerca encendían píxeles sueltos de un blanco saturado.
const float kSeaGlintMinAlpha2 = 0.015;
// Agua de rompiente: extinción (1/m) y reflectancia difusa de la arena fina y
// las burbujas que levantan los bores (verde lechoso claro).
const float kTurbidExtinction = 5.0;
// La lámina de lavado (pocos cm) es más clara: se ve la arena a través.
const float kSwashTurbid = 0.35;
const vec3 kTurbidReflectance = vec3(0.40, 0.50, 0.47);
// Carga en suspensión de un río de aguas blancas (limo y arcilla andinos):
// disco de Secchi de 20-40 cm y reflectancia ocre. u_river_sediment ∈ [0,1]
// la fija el mundo; 0 = agua dulce clara.
uniform float u_river_sediment = 0.0;
// Carga en suspensión del píxel: la corriente la mantiene; en agua quieta
// (lago, meandro abandonado) decanta y queda agua oscura y clara.
float g_sediment = 0.0;
const float kStillWaterSediment = 0.12;
const float kSedimentExtinction = 5.0;
const vec3 kSedimentReflectance = vec3(0.40, 0.30, 0.17);

// Radiancia que sale del agua (sin fondo) y transmitancia del camino
// sol → lecho → cámara para un calado h. Ángulos refractados por Snell sobre
// la lámina en reposo (el camino no depende del rizado fino). marine = 1 en el
// mar y en la boca del río ya mezclada con él (agua clara sobre arena), 0 en
// el agua dulce turbia de cauces y lagos. turbid ∈ [0,1]: arena en suspensión
// de la zona de rompiente (T3): los bores levantan el fondo y el agua somera
// se vuelve lechosa, verde claro arenoso, y deja de transparentar el lecho.
vec3 water_column(float h, vec3 view_dir, float marine, float turbid, out vec3 trans) {
    vec3 sigma_a = kSigmaA + kCdomA * (1.0 - marine);
    float b = mix(0.25, 0.06, marine);
    // Mar con partícula fina: azul verdoso hondo (iter. 7: menos verde y
    // retrodispersión que antes, el mar abierto se leía turquesa de piscina).
    // Agua dulce (iter. 10): retrodispersión verde azulada de limo fino, no
    // gris neutro; con la columna alargada el cauce se lee como cinta de agua
    // de color propio y no como lecho de grava visto a través de un cristal.
    vec3 b_b = mix(vec3(0.030, 0.060, 0.070), vec3(0.012, 0.050, 0.070), marine);
    float inv_n2 = 1.0 / (kWaterIor * kWaterIor);
    float cv = sqrt(1.0 - (1.0 - view_dir.y * view_dir.y) * inv_n2);
    float sy = max(u_sun_dir.y, 0.0);
    float cs = sqrt(1.0 - (1.0 - sy * sy) * inv_n2);
    float path = h * (1.0 / cv + 1.0 / cs);
    // Arena y burbujas en suspensión: dispersor casi conservativo (albedo de
    // dispersión simple alto) que se suma a la extinción del agua.
    vec3 tau_w = (sigma_a + b) * path;
    float tau_t = kTurbidExtinction * turbid * path;
    float tau_s = kSedimentExtinction * g_sediment * (1.0 - marine) * path;
    trans = exp(-(tau_w + tau_t + tau_s));
    // Irradiancia bajo la superficie en las unidades del terreno
    // (cielo 0.40 + sol 1.10·cos), menos lo que refleja la lámina al sol.
    float e_w = 0.40 + 1.10 * sy * 0.97;
    vec3 r_inf = 0.33 * b_b / (sigma_a + b_b);
    vec3 r = (r_inf * tau_w + kTurbidReflectance * tau_t + kSedimentReflectance * tau_s)
           / max(tau_w + tau_t + tau_s, vec3(1e-4));
    return e_w * r * (1.0 - trans);
}

// Destello solar: BRDF de microfacetas GGX + visibilidad de Smith correlada
// + Fresnel de Schlick en el semivector. Irradiancia solar = 1.10·π (la del
// terreno lambertiano en sus unidades).
vec3 sun_glint(vec3 n, vec3 v, float alpha2) {
    vec3 l = u_sun_dir;
    vec3 h = normalize(v + l);
    float nl = max(dot(n, l), 0.0);
    float nv = max(dot(n, v), 1e-3);
    float nh = max(dot(n, h), 0.0);
    float dd = nh * nh * (alpha2 - 1.0) + 1.0;
    float d = alpha2 / (3.14159265 * dd * dd);
    float vis = 0.5 / (nl * sqrt(nv * nv * (1.0 - alpha2) + alpha2)
                     + nv * sqrt(nl * nl * (1.0 - alpha2) + alpha2) + 1e-5);
    float f = 0.02 + 0.98 * pow(1.0 - clamp(dot(v, h), 0.0, 1.0), 5.0);
    return vec3(1.0, 0.95, 0.86) * (3.4557 * d * vis * f * nl);
}
)glsl" R"glsl(
// LAVADO Y ARENA MOJADA (T3). elev = cota sobre el mar del punto (negativa
// bajo el agua) leída del MISMO calado filtrado en el plano del mar y en la
// lámina de lavado: en la línea de agua las dos mallas dan el mismo valor y
// el contacto no se ve aunque el terreno visible sea un LOD facetado.
// La paleta ya pinta la arena mojada sobre el mar (beach_sand) y el terreno
// sumergido toma el gris del fondo marino: en la línea de agua había un salto
// de tono que seguía las caras del LOD. Bajo pocos cm de agua la transmitancia
// lleva ese gris al de la arena mojada (kSeabedToWetSand = cociente de los dos
// albedos, misma luz a ambos lados) y lo suelta con el calado, cuando ya
// manda el color del agua.
const vec3 kSeabedToWetSand = vec3(1.0, 0.86, 0.76);
// Empapado extra que deja la retirada de cada ola sobre la arena mojada.
const vec3 kSoakedSand = vec3(0.84, 0.86, 0.90);

struct Swash {
    float covered; // 1 = bajo el lavado o el mar
    float front;   // espuma del frente del lavado
    vec3 wet;      // transmitancia de la arena mojada
    float sheen;   // película brillante que deja la retirada
    float film;    // espesor de la lámina de lavado (m)
    float uprush;  // 1 mientras la lámina sube
};

Swash shore_swash(float elev, ShoreWave s, float fw) {
    float z = swash_level(s);
    float aw = max(fw, 0.003);
    float covered = smoothstep(-aw, aw, z - elev);
    // El frente lleva ~1 m de espuma en horizontal (pendiente × 1 m en cota):
    // al subir es un bore blanco, al retirarse un cordón fino.
    float band = s.beach * 1.2 + aw;
    float uprush = 1.0 - smoothstep(0.18, 0.40, s.shore_q);
    float front = covered * (1.0 - smoothstep(0.0, band, z - elev)) * mix(0.5, 1.0, uprush)
                * smoothstep(0.0, 0.04, s.runup);
    float sheen = (1.0 - covered) * (1.0 - smoothstep(0.0, 0.5 * s.runup_max + 0.02, elev - z))
                * smoothstep(0.3, 0.6, s.shore_q);
    // Bajo el mar: gris del fondo → arena mojada en la playa somera (la
    // pendiente suave delata arena; la roca y la grava son empinadas).
    float sandy = 1.0 - smoothstep(0.08, 0.20, s.beach);
    vec3 wet = elev < 0.0
        ? mix(vec3(1.0), kSeabedToWetSand, sandy * (1.0 - smoothstep(0.05, 0.9, -elev)))
        : mix(vec3(1.0), kSoakedSand, sheen);
    // Espesor de agua hasta la cota del lavado: el mismo a los dos lados de
    // la línea de agua (en el mar, calado + cota del lavado).
    return Swash(covered, front, wet, sheen, max(z - elev, 0.0), uprush);
}

// Brillo de la arena empapada: reflejo especular del cielo con el Fresnel de
// una película plana.
vec3 wet_sheen(vec3 view_dir, float sheen) {
    vec3 r = reflect(-view_dir, vec3(0.0, 1.0, 0.0));
    float f = 0.02 + 0.98 * pow(1.0 - clamp(view_dir.y, 0.0, 1.0), 5.0);
    return sheen * 0.6 * f * sky_color(r);
}

// Energía de oleaje bajo la lámina interior (banda litoral; 0 tierra adentro).
float shore_energy() {
    return texture(u_seabed, domain_uv()).g;
}

// Óptica de boca: la lámina dulce que se mezcla con el mar (remanso a su cota
// o banda de oleaje) es agua clara sobre arena, no el río turbio de monte.
float estuary_marine(float wave_e) {
    return max(v_remanso, smoothstep(0.05, 0.30, wave_e))
         * (1.0 - smoothstep(0.8, 3.0, v_world_pos.y - u_sea_level));
}

// CAÍDA DE AGUA. Un tramo con whitewater cuya lámina cae a más de ~50° es agua
// aireada, no una cinta de río: la hidrología marca la mitad de las celdas de
// una cascada como rápido (0.5) y la otra como escalón (1), así que decide la
// pendiente de la lámina A LO LARGO DE LA CORRIENTE: la de la cara, porque la
// normal suave llega acotada a 0.35 (mesher: kMaxSurfaceSlope), y proyectada
// en la velocidad, porque el borde de la cinta cae de lado a la orilla y no es
// caída. Los rápidos tendidos siguen siendo vetas sueltas.
const vec2 kFallTan = vec2(0.35, 0.95);  // tangente de la lámina: río → caída
const float kFallSpeed = 9.0;          // m/s, velocidad límite del agua aireada
const vec2 kFallStreak = vec2(2.6, 0.32);  // 1/m: hilos estrechos y alargados
// Desvío lateral de los hilos (m): sin él corrían paralelos a la orilla y
// calcaban cada pliegue de la lámina sobre los escalones del lecho.
const float kFallWander = 0.5;
const vec2 kFallCover = vec2(0.58, 1.0);   // espuma entre hilos y en ellos
const float kFallMeanCover = 0.85;         // media, cuando el hilo no se resuelve
// Devuelve (caída, cortina): cortina = 1 donde la cara cae de verdad.
vec2 fall_amount(vec3 face_n) {
    vec2 flow = v_river.xz / max(length(v_river.xz), 1e-3);
    float tan_s = dot(face_n.xz, flow) / max(face_n.y, 1e-2);
    float curtain = smoothstep(kFallTan.x, kFallTan.y, tan_s);
    float steep = smoothstep(0.05, 0.5, v_ww) * curtain;
    // Un escalón declarado es caída aunque un triángulo suelto quede tendido:
    // sin esto la cortina enseñaba la triangulación.
    return vec2(max(steep, smoothstep(0.6, 0.95, v_ww)), curtain);
}

// Hilos de la caída en coordenadas de la cortina (a lo ancho, cota): dos capas
// que bajan a distinta velocidad. En planta el ruido se estiraba por la pared
// y no caía. fp = huella del píxel sobre la cortina (m).
float fall_foam(float fp) {
    vec2 across = normalize(vec2(-v_surf_n.z, v_surf_n.x) + vec2(1e-5, 0.0));
    float u = v_half > 0.0 ? v_lateral : dot(v_world_pos.xz, across);
    u += kFallWander * (w_vnoise(v_world_pos.xz * 0.55 + vec2(0.0, 0.30 * v_world_pos.y)) - 0.5);
    float y = v_world_pos.y + kFallSpeed * u_time;
    float thick = w_vnoise(vec2(u, y) * kFallStreak);
    float fine = w_vnoise(vec2(u * 2.3 + 4.7, y + 0.35 * kFallSpeed * u_time) * kFallStreak);
    float strand = smoothstep(0.30, 0.62, 0.6 * thick + 0.4 * fine);
    float cover = mix(kFallCover.x, kFallCover.y, strand);
    return mix(cover, kFallMeanCover, smoothstep(0.3, 1.2, fp));
}

// Vetas de espuma de rápidos y cascadas (whitewater de la hidrología, 0.5 =
// rápidos, 1 = caída) arrastradas por la corriente con el mismo flow map.
// Los rápidos (0.5) solo dejan vetas sueltas; la espuma plena queda para los
// escalones del lecho (1 = caída). A distancia el ruido se sustituye por una
// media baja: antes cada cauce de montaña era una raya blanca discontinua.
const vec2 kPoolCover = vec2(0.10, 0.70);  // escalón declarado con agua tendida
const float kPoolMeanCover = 0.32;
// Hilos de espuma tendidos en la corriente: media de un ruido fino a lo largo de
// la velocidad. Con ruido isótropo la espuma salía en manchas redondas.
float flow_strands(vec2 p, vec2 dir) {
    float sum = 0.0;
    // Paso menor que el grano del ruido: con uno mayor salían puntos en fila.
    for (int i = -4; i <= 4; ++i) {
        sum += w_vnoise((p + dir * (0.32 * float(i))) * 1.9);
    }
    return 0.5 + 1.9 * (sum / 9.0 - 0.5); // la media pierde contraste
}
const float kTorrentMeanCover = 0.45; // espuma media de un torrente lejano
float river_foam(vec2 vel, float footprint, vec2 fall) {
    float fall_fp = max(footprint, fwidth(v_world_pos.y));
    if (v_ww <= 0.05) {
        return 0.0;
    }
    vec3 ph = flow_phases(v_world_pos.xz);
    vec2 adv = flow_advection(vel);
    vec2 dir = vel / max(length(vel), 1e-3);
    float f0 = flow_strands(v_world_pos.xz - adv * (ph.x * kFlowPeriod), dir);
    float f1 = flow_strands(v_world_pos.xz - adv * (ph.y * kFlowPeriod) + vec2(7.3, -3.1), dir);
    float streak = smoothstep(0.46, 0.78, mix(f0, f1, ph.z));
    // La poza al pie de un salto también está declarada como escalón, pero es
    // agua tendida: a cota constante los hilos de la cortina latían a la vez en
    // toda ella. Ahí la espuma viaja con la corriente.
    float pool = mix(mix(kPoolCover.x, kPoolCover.y, streak), kPoolMeanCover,
                     smoothstep(0.4, 2.0, footprint));
    streak = mix(streak, 0.25, smoothstep(0.4, 2.0, footprint));
    float step_k = smoothstep(0.6, 0.95, v_ww);
    float foam = clamp(mix(0.30, 0.95, step_k) * streak * smoothstep(0.05, 0.5, v_ww), 0.0, 1.0);
    // De lejos el torrente es una sola cosa: rápidos y saltos se alternan cada
    // pocos metros y, sin promediar, el cauce salía a trazos blancos y oscuros.
    float far_k = smoothstep(0.3, 1.5, footprint);
    float reach_mean = kTorrentMeanCover * smoothstep(0.05, 0.45, v_ww);
    foam = mix(foam, reach_mean, far_k);
    fall.x *= 1.0 - far_k;
    return fall.x > 0.0 ? mix(foam, mix(pool, fall_foam(fall_fp), fall.y), fall.x) : foam;
}
)glsl" R"glsl(
// REFLEJO DE LA RIBERA en ríos y lagos. A ras de agua el Fresnel tiende a 1 y,
// sin orilla que reflejar, el cauce era una banda blanca pegada al bosque. El
// rayo reflejado se marcha contra suelo + copas: la altura del dosel se deduce
// de su cobertura, la misma población de árboles que se dibuja.
const int kBankSteps = 12;          // con 4 la mancha se rompía en islotes
const float kBankNearM = 6.0;       // primer paso
const float kBankGrowth = 1.4511;   // 60^(1/11): el último cae a 360 m
const float kBankCrownM = 22.0;     // altura de un dosel cerrado
const vec2 kBankSoft = vec2(0.06, 0.14); // penumbra angular (rad)
// Las copas vistas de lado enseñan su cara en sombra y los huecos entre ellas.
const float kBankCrownShade = 0.55;
// Sol que atraviesa las hojas a contraluz (kLeafTransmission del terreno):
// sin él la orilla de enfrente se reflejaba como una raya negra.
const float kBankLeafTransmission = 0.50;
// Texeles de dosel (8 m) que abarca el cono del rayo por metro recorrido: se
// lee el mipmap de ese tamaño. Con el nivel 0 cada paso caía en una copa o en
// un hueco sueltos y el reflejo salía en manchas como hojas de nenúfar.
const float kBankConePerM = 0.25 / 8.0;

// Color difuso del suelo de la ribera: el de la llanura en los mundos de
// tierra firme (un cañón no tiene prado) y, en los de mar, el medio por cota.
// Tierra adentro, una pared (rise = m del terreno sobre el agua) es roca desnuda
// y no suelo de llanura: el cañón se reflejaba naranja.
const vec3 kBankWallRock = vec3(0.50, 0.44, 0.33);
vec3 bank_ground(float y, vec3 n, float rise) {
    return dot(u_horizon_ground, vec3(1.0)) > 0.0
                 ? mix(u_horizon_ground, kBankWallRock, smoothstep(4.0, 14.0, rise))
                                                  : reflected_land_albedo(y, n);
}

// Devuelve (radiancia premultiplicada, cobertura). La cobertura es el máximo
// de la de cada paso, continua en la dirección del rayo: ni aciertos binarios
// ni bordes duros. Hasta 24 lecturas; sale en cuanto la ribera lo tapa todo.
vec4 bank_reflection(vec3 p, vec3 r, float soft) {
    vec3 n = normalize(vec3(-r.x, 0.8, -r.z)); // orilla de cara al agua
    float ground_light = 0.40 + 1.10 * max(dot(n, u_sun_dir), 0.0);
    vec3 back = normalize(vec3(r.x, 0.8, r.z)); // cara de la copa que da al sol
    float crown_light = max(ground_light, 0.40 + 1.10 * kBankLeafTransmission
                                                * max(dot(back, u_sun_dir), 0.0));
    vec3 sum = vec3(0.0);
    float cover = 0.0;
    float reach = 0.0;
    float t = kBankNearM;
    for (int i = 0; i < kBankSteps && cover < 0.99; ++i) {
        vec3 q = p + r * t;
        vec4 crown = textureLod(u_canopy, q.xz / (2.0 * u_domain_half) + 0.5,
                                max(log2(t * kBankConePerM), 0.0));
        float ground = land_height(q.xz);
        float closed = clamp(crown.a, 0.0, 1.0);
        float gap = (q.y - ground - kBankCrownM * closed) / t;
        float gain = max(1.0 - smoothstep(-soft, soft, gap) - cover, 0.0);
        if (gain > 0.0) {
            // El rayo rasante toca el pie de la pared: su altura está más allá.
            float wall = max(ground, land_height(p.xz + r.xz * (1.35 * t + 8.0))) - p.y;
            sum += gain * mix(bank_ground(ground, n, wall) * ground_light,
                              crown.rgb * (kBankCrownShade * crown_light),
                              smoothstep(0.05, 0.4, closed));
            reach += gain * t;
            cover += gain;
        }
        t *= kBankGrowth;
    }
    if (cover <= 0.0) {
        return vec4(0.0);
    }
    vec3 lit = apply_atmosphere(sum / cover, p, p + r * (reach / cover));
    return vec4(lit * cover, cover);
}

struct Optics {
    vec3 radiance; // radiancia que añade el agua
    vec3 trans;    // transmitancia por canal de lo que hay detrás
};

// Óptica de la lámina: Fresnel entre el cielo (y la isla) reflejado y la luz
// que sale de la columna, más el destello solar. refl_k escala la reflexión
// (película somera, cinta lejana) y glint_k el destello.
Optics water_optics(WaterSurf surf, vec3 view_dir, float optical_depth, float marine,
                    float turbid, bool sea, float refl_k, float glint_k) {
    vec3 refl;
    float fresnel;
    if (sea) {
        fresnel = sea_fresnel(surf.n, view_dir, refl);
    } else {
        refl = reflect(-view_dir, surf.n);
        // Cota superior: el producto de dos unitarios pasa de 1 por redondeo y
        // pow() con base negativa da NaN (mirando el agua en vertical).
        float cos_v = clamp(dot(view_dir, surf.n), 0.0, 1.0);
        fresnel = 0.02 + 0.98 * pow(1.0 - cos_v, 5.0);
    }
    fresnel *= refl_k;
    refl.y = abs(refl.y); // el espejo del agua nunca mira bajo el horizonte
    vec3 trans;
    vec3 body = water_column(optical_depth, view_dir, marine, turbid, trans);
    vec4 cloud = cloud_layer(refl);
    vec3 sky_refl = mix(sky_color(refl), cloud.rgb,
                        cloud.a * (sea ? kSeaCloudRefl : kInlandCloudRefl));
    // Reflejo de la isla: solo donde el Fresnel pesa (mirando hacia abajo no
    // se ve y no se paga).
    if (sea && fresnel > 0.03) {
        vec3 r_isl = reflect(-view_dir, normalize(mix(vec3(0.0, 1.0, 0.0), surf.n, 0.75)));
        r_isl.y = abs(r_isl.y);
        float soft = clamp(1.4 * sqrt(surf.alpha2), 0.01, 0.2);
        vec4 isl = island_reflection(v_world_pos, r_isl, soft);
        sky_refl = mix(sky_refl, isl.rgb, isl.a * smoothstep(0.03, 0.05, fresnel));
    }
    if (u_is_sea == 0 && fresnel > 0.03) {
        vec3 r_bank = reflect(-view_dir, normalize(mix(vec3(0.0, 1.0, 0.0), surf.n, 0.6)));
        r_bank.y = abs(r_bank.y);
        vec4 bank = bank_reflection(v_world_pos, r_bank,
                                    clamp(sqrt(surf.alpha2), kBankSoft.x, kBankSoft.y));
        float k = smoothstep(0.03, 0.06, fresnel);
        sky_refl = sky_refl * (1.0 - bank.a * k) + bank.rgb * k;
        glint_k *= 1.0 - bank.a * k; // la orilla que se refleja tapa el sol
    }
    float a2 = sea ? max(surf.alpha2, kSeaGlintMinAlpha2) : surf.alpha2;
    vec3 radiance = fresnel * sky_refl + (1.0 - fresnel) * body
                  + sun_glint(surf.n, view_dir, a2) * glint_k;
    return Optics(radiance, trans * (1.0 - fresnel));
}

// Espuma = agua aireada: difusor blanco casi opaco.
Optics add_foam(Optics o, float foam) {
    vec3 foam_col = vec3(0.95, 0.97, 0.98) * (0.55 + 1.15 * max(u_sun_dir.y, 0.0));
    return Optics(mix(o.radiance, foam_col, foam * 0.9), o.trans * (1.0 - foam * 0.9));
}

// Estilización del mar: la columna óptica se acorta (kSeaOpticalScale) para
// que el degradado arena → turquesa → azul marino se extienda más mar adentro
// y se lea la batimetría desde lejos. Ríos y lagos (iter. 10): al revés, la
// columna se alarga ×kInlandOpticalScale (menos en la boca, que ya es agua
// clara de mar): así el núcleo es una cinta de color propio y solo el margen
// de pocos centímetros deja ver el lecho.
const float kSeaOpticalScale = 0.6;
const float kInlandOpticalScale = 2.0;

// Espuma del frente del lavado, con el encaje rompiendo su borde de atrás.
float swash_foam(Swash s, float lace) {
    float body = s.covered * s.uprush * 0.45 * smoothstep(0.45, 0.85, lace)
               * (1.0 - smoothstep(0.0, 0.06, s.film));
    return max(s.front * mix(0.55, 1.0, smoothstep(0.25, 0.65, lace)), body);
}

Optics shade_sea(vec2 wd, float footprint, vec3 view_dir) {
    float fw_depth;
    vec3 bottom = sea_bottom(fw_depth);
    vec2 uv = domain_uv();
    vec2 p = v_world_pos.xz;
    float depth = max(bottom.r, 0.0);
    vec2 de = vec2(depth, bottom.g);
    ShoreWave sw = shore_wave(p, uv, depth, sea_open_energy(de), bottom.b, wd);
    float phase_aw = fwidth(sw.phase);
    WaterSurf surf = sea_surface(p, wd, de, sw);
    Swash s = shore_swash(-bottom.r, sw, fw_depth);
    // Película de pocos cm: no forma un espejo continuo (sin esto la orilla
    // somera reflejaba el cielo entero y dibujaba la línea de agua).
    float film_k = 1.0 - exp(-s.film * 6.0);
    // Turbidez de rompiente: donde rompen las olas y hacia la orilla; en la
    // línea de agua, la misma que la lámina de lavado (sin costura).
    float turbid = sw.weight * smoothstep(0.45, 1.2, sw.ratio) * smoothstep(0.05, 0.25, de.y);
    turbid = mix(kSwashTurbid * smoothstep(0.05, 0.25, de.y), turbid, smoothstep(0.0, 0.5, depth));
    Optics o = water_optics(surf, view_dir, s.film * kSeaOpticalScale, 1.0, turbid, true,
                            film_k, film_k);
    o.radiance = o.radiance * s.covered + wet_sheen(view_dir, s.sheen);
    o.trans = mix(vec3(1.0), o.trans, s.covered) * s.wet;
    float lace = foam_lace(p, wd);
    float foam = max(surf_foam(sw, p, footprint, lace, phase_aw), swash_foam(s, lace));
    return add_foam(o, foam);
}

// Pendiente de orilla (|∇calado|) entre la que se pasa de playa a pared.
const vec2 kWallSlope = vec2(0.20, 0.40);
// Normal vertical de la lámina entre la que deja de ser y es espejo de cielo.
const vec2 kSheetMirrorNy = vec2(0.75, 0.95);
const float kShoreSheetLiftM = 0.03; // m, terrain::kShoreSheetLiftM

// Lámina de lavado sobre la playa (mesher: build_shore_sheet): solo donde la
// ola sube o acaba de retirarse; lo demás se descarta.
Optics shade_swash_sheet(vec2 wd, float footprint, vec3 view_dir, vec3 face_n) {
    vec2 uv = domain_uv();
    vec4 b = texture(u_seabed, uv);
    vec2 p = v_world_pos.xz;
    ShoreWave sw = shore_wave(p, uv, 0.0, b.g, u_travel_cap, wd);
    // Dos cotas del mismo punto: la del calado filtrado, que casa sin costura
    // con el plano del mar en la playa tendida, y la de la propia lámina, que
    // en una pared es la única que acaba donde acaba el remonte (el texel de
    // 4.9 m la promedia con el agua del pie).
    float tex_elev = -b.r;
    float sheet_elev = v_world_pos.y - u_sea_level - kShoreSheetLiftM;
    float elev = mix(tex_elev, sheet_elev, smoothstep(kWallSlope.x, kWallSlope.y, sw.beach));
    float fw = fwidth(elev);
    if (elev > sw.setup + sw.runup_max + 0.05) {
        discard;
    }
    // El calado filtrado (texel de 4.9 m) y el LOD del terreno no cortan el
    // mar en el mismo sitio: donde la textura ya da mar pero el terreno sigue
    // fuera del agua, la lámina continúa con la película de la orilla. Donde
    // el plano del mar sí se ve, la lámina queda debajo y no pasa el z-test.
    Swash s = shore_swash(max(elev, 0.0), sw, fw);
    if (s.covered <= 0.0 && s.sheen <= 0.005) {
        discard; // arena seca o con la mojadura que ya pinta la paleta
    }
    Optics o = Optics(wet_sheen(view_dir, s.sheen), s.wet);
    if (s.covered > 0.0) {
        WaterSurf surf = sea_waves(p, wd, 0.25);
        // La película que escurre por una pared no es un espejo tendido: con
        // la normal casi vertical del oleaje reflejaba el horizonte claro y la
        // franja mojada se veía como un zócalo de hielo.
        float film_k = (1.0 - exp(-s.film * 6.0)) * smoothstep(kSheetMirrorNy.x, kSheetMirrorNy.y, face_n.y);
        float turbid = kSwashTurbid * smoothstep(0.05, 0.25, b.g);
        Optics w = water_optics(surf, view_dir, s.film * kSeaOpticalScale, 1.0, turbid, false,
                                film_k, film_k);
        o.radiance = mix(o.radiance, w.radiance, s.covered);
        o.trans = mix(o.trans, w.trans * s.wet, s.covered);
    }
    return add_foam(o, swash_foam(s, foam_lace(p, wd)));
}

// Boca del río: la lámina dulce a cota de mar dentro de la banda de oleaje
// recibe la rompiente (espuma donde el cauce se encuentra con las olas).
float mouth_foam(float depth, float energy, vec2 wd, float footprint, float phase_aw) {
    float k = v_remanso * smoothstep(0.05, 0.30, energy);
    if (k <= 0.0) {
        return 0.0;
    }
    vec2 uv = domain_uv();
    vec2 p = v_world_pos.xz;
    ShoreWave sw = shore_wave(p, uv, depth, energy, texture(u_seabed, uv).b, wd);
    return k * surf_foam(sw, p, footprint, foam_lace(p, wd), phase_aw);
}

// CINTA DEL RÍO (T3, terrain/river_ribbon): solo hay agua a menos de un
// semiancho del eje suavizado; la orilla sigue la curva, no los escalones de
// celda del cauce tallado. Devuelve (cobertura, distancia relativa al eje).
// Una cinta más estrecha que el píxel se ensancha hasta un píxel con la
// opacidad repartida (la cobertura media se conserva: no centellea).
vec2 river_ribbon(float footprint) {
    if (v_half <= 0.0) {
        return vec2(1.0, 0.0);
    }
    // La orilla entra y sale con las piedras y las matas; cada margen, por su cuenta.
    float ragged = 0.34 * (w_vnoise(v_world_pos.xz * 0.45) - 0.5)
                 + 0.22 * (w_vnoise(v_world_pos.xz * 1.7 + 3.1) - 0.5);
    float hw = max(v_half * (1.0 + ragged * (1.0 - smoothstep(0.4, 1.5, footprint))),
                   0.75 * footprint);
    float edge = max(0.8 * footprint, 0.10);
    float r = abs(v_lateral);
    float cover = (1.0 - smoothstep(hw - 0.5 * edge, hw + 0.5 * edge, r)) * (v_half / hw);
    return vec2(cover, r / hw);
}

// Grava mojada de la orilla (transmitancia): banda de ~0.7 m fuera de la
// cinta, donde la lámina sube y baja con el caudal.
vec3 wet_bank(float rel, float half_w) {
    float band = 0.7 / max(half_w, 0.5);
    float k = smoothstep(1.0, 1.0 + 0.3 * band, rel) * (1.0 - smoothstep(1.0 + 0.5 * band, 1.0 + band, rel));
    return mix(vec3(1.0), vec3(0.78, 0.80, 0.82), k);
}

Optics shade_inland(vec2 wd, float footprint, vec3 view_dir, vec3 face_n) {
    vec2 rib = river_ribbon(footprint);
    // Sección parabólica: hondo en el eje y somero hacia la orilla.
    float profile = v_half > 0.0 ? clamp(1.6 * (1.0 - rib.y * rib.y), 0.0, 1.5) : 1.0;
    float depth = max(v_river.y, 0.0) * profile;
    float energy = shore_energy();
    float marine = estuary_marine(energy);
    float phase_aw = fwidth(texture(u_seabed, domain_uv()).b / u_wave_period);
    WaterSurf surf = inland_surface(v_world_pos.xz, wd, footprint);
    vec2 fall = fall_amount(face_n);
    // PARED DE AGUA: en el borde de la cinta del río los triángulos que caen
    // a la orilla son casi verticales; se desvanecen salvo en cascadas y
    // rápidos declarados (whitewater), donde la cortina es real.
    float wall_k = (1.0 - smoothstep(0.30, 0.60, face_n.y))
                 * (1.0 - smoothstep(0.40, 0.75, v_ww)) * (1.0 - fall.x);
    // Una película de pocos cm rota por el lecho no forma un espejo continuo;
    // cauce lejano (huella > 0.5 m): una cinta de un píxel con el Fresnel
    // rasante del cielo se leía como raya blanca: pesa el color del agua.
    float film_k = 1.0 - exp(-depth * 4.0);
    float far_river = smoothstep(0.5, 3.0, footprint);
    float optical = depth * mix(kInlandOpticalScale, 1.0, marine);
    // El agua aireada de una caída no es un espejo: ni cielo ni destello.
    float white = river_foam(v_river.xz, footprint, fall);
    float mirror_k = film_k * (1.0 - fall.x * white);
    Optics o = water_optics(surf, view_dir, optical, marine, 0.0, false,
                            mirror_k * (1.0 - 0.2 * far_river),
                            mirror_k * (1.0 - wall_k) * (1.0 - 0.3 * far_river));
    o = add_foam(o, max(white,
                        mouth_foam(depth, energy, wd, footprint, phase_aw)));
    // FLECO de orilla: en el agua de pocos cm el borde se deshilacha con
    // ruido fino en vez de cortar al escalón de la celda. Junto con la pared
    // de cinta, devuelve la transmitancia hacia 1 (solo queda la orilla).
    float keep = 1.0 - 0.85 * wall_k;
    if (v_half <= 0.0 && depth < 0.15) {
        keep *= mix(0.4 + 0.6 * w_vnoise(v_world_pos.xz * 1.7), 1.0, depth / 0.15);
    }
    keep *= rib.x;
    o.radiance *= keep;
    o.trans = mix(v_half > 0.0 ? wet_bank(rib.y, v_half) : vec3(1.0), o.trans, keep);
    return o;
}
)glsl" R"glsl(
void main() {
    // Huella del píxel en el plano del agua (m): decide qué olas se resuelven.
    vec3 dpx = dFdx(v_world_pos);
    vec3 dpy = dFdy(v_world_pos);
    float footprint = max(length(dpx.xz), length(dpy.xz)) + 1e-3;
    g_pixel_xz = vec4(dpx.xz, dpy.xz);
    g_sediment = u_river_sediment
               * mix(kStillWaterSediment, 1.0, smoothstep(0.03, 0.30, length(v_river.xz)));
    vec3 face_n = normalize(cross(dpx, dpy));
    vec3 view_dir = normalize(u_camera_pos - v_world_pos);
    vec2 wd = normalize(u_wave_dir.xz + vec2(1e-5, 0.0));

    Optics o;
    if (u_is_sea == 1) {
        o = shade_sea(wd, footprint, view_dir);
    } else if (u_is_sea == 2) {
        o = shade_swash_sheet(wd, footprint, view_dir, face_n);
    } else {
        o = shade_inland(wd, footprint, view_dir, face_n);
    }

    // La perspectiva aérea actúa sobre el conjunto agua + lecho: el lecho ya
    // lleva la suya, así que basta con aplicarla a la parte opaca (1 − T) del
    // agua. lit es la radiancia HDR por unidad de opacidad; se tonemapea como
    // cualquier otro material antes de la mezcla de doble fuente.
    vec3 opacity = max(vec3(1.0) - o.trans, vec3(1e-3));
    vec3 lit = o.radiance / opacity;
    vec3 color = tonemap(apply_atmosphere(lit, u_camera_pos, v_world_pos));
    frag_color = vec4(color * opacity, 1.0);
    frag_trans = vec4(o.trans, 1.0);
}
)glsl";

} // namespace render
