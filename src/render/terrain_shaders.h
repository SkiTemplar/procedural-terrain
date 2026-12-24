#pragma once

#include "render/atmosphere_glsl.h"
#include "render/clouds_glsl.h"
#include "render/forest_floor_glsl.h"
#include "render/ground_layers_glsl.h"
#include "render/rock_relief_glsl.h"
#include "render/shadow_shaders.h"
#include "render/stony_ground_glsl.h"
#include "render/terrain_shader_constants.h"
#include "render/turf_glsl.h"

namespace render {

// Flat shading sin duplicar vértices: la normal por cara sale de las derivadas
// de pantalla (dFdx/dFdy) y el color va `flat` (un color por triángulo).
constexpr const char* kTerrainVert = R"glsl(
#version 460 core
layout (location = 0) in vec3 a_pos;
layout (location = 1) in vec3 a_color;
layout (location = 2) in vec3 a_layers; // nieve, arena, estratos (Palette::Layers)
layout (location = 3) in vec2 a_light; // x = sombra arrojada, y = AO de cielo

uniform mat4 u_view;
uniform mat4 u_proj;
uniform vec3 u_camera_pos;
// Distancias (m, en 3D) entre las que los árboles instanciados desaparecen
// uno a uno (PT_GLSL_VEG_FAR_FADE); el dosel lejano entra antes.
uniform float u_veg_fade_start;
uniform float u_terrain_half;
)glsl" PT_GLSL_STRATA_LOOKUP R"glsl(
out vec3 v_rel_pos; // posición respecto a la cámara
flat out vec3 v_color;
out vec3 v_color_smooth;
out vec3 v_layers;
out vec3 v_strata; // color de la serie en el nodo
out vec2 v_light;
out float v_canopy_far; // peso del dosel lejano por distancia (interpolado)
invariant gl_Position; // la misma profundidad que kDepthTerrainVert

// Sotobosque a media distancia: el suelo entre copas está en su sombra y
// toma la mitad del tono del dosel; sin esto la pradera clara entre árboles
// sueltos convertía el bosque en un moteado de alto contraste.
const float kUnderstoryShade = 0.5;
// El dosel pintado está entero (fracción de u_veg_fade_start) antes de que
// falte el primer árbol: si entra a la vez, asoma un anillo de suelo claro.
const float kCanopyLeadIn = 0.75;

float canopy_far(vec3 p) {
    float d = length(p - u_camera_pos);
    return max(smoothstep(kCanopyLeadIn * u_veg_fade_start, u_veg_fade_start, d),
               kUnderstoryShade * smoothstep(150.0, 700.0, d));
}

void main() {
    v_canopy_far = canopy_far(a_pos);
    v_rel_pos = a_pos - u_camera_pos;
    v_color = a_color;
    v_color_smooth = a_color;
    v_layers = a_layers;
    v_strata = (u_layers_enabled != 0 && u_has_strata != 0)
        ? textureLod(u_strata_color, vec2(strata_coord(a_pos, u_terrain_half), 0.5), 0.0).rgb
        : vec3(1.0);
    v_light = a_light;
    gl_Position = u_proj * u_view * vec4(a_pos, 1.0);
}
)glsl";

// Cuerpo del fragment del terreno, compartido con la vegetación (kVegFrag).
#define PT_GLSL_TERRAIN_FRAG_BODY R"glsl(
// La posición llega respecto a la cámara: a miles de metros del origen un
// float32 avanza a saltos de 0.1-0.2 mm, lo que mide un píxel cercano, y la
// normal sacada de sus derivadas salía con una trama de tela.
in vec3 v_rel_pos;
vec3 v_world_pos; // se reconstruye al entrar en main
flat in vec3 v_color;
#ifdef PT_VEG
#define v_color_smooth v_color
#define v_light vec2(1.0)
#else
in vec3 v_color_smooth;
in vec2 v_light;             // x = sombra arrojada (1=al sol), y = AO de cielo
in float v_canopy_far;       // dosel lejano: peso por distancia
#endif

uniform vec3 u_camera_pos;
uniform float u_smooth_blend; // 1 = sombreado suave; 0 = solo flat (vegetacion o comparacion)
uniform int u_smooth_shading; // 1 = sombreado suave con normal map; 0 = flat
uniform float u_sea_level;    // m; la vegetación lo deja muy bajo (sin efecto)
uniform int u_detail_enabled;
uniform float u_detail_intensity;
uniform float u_terrain_half;
uniform float u_sharp_relief;
uniform float u_sand_ripples;
uniform vec3 u_wind_dir;
// Unidades fijas (render/terrain_shader_constants.h). La vegetación comparte
// este fragment: con binding explícito los samplers nunca caen en la
// unidad 0 (fondo marino del agua) ni comparten unidad con otro tipo.
layout(binding = )glsl" PT_GLSL_STR(PT_DETAIL_ALBEDO_UNIT) R"glsl() uniform sampler2DArray u_detail_albedo;
layout(binding = )glsl" PT_GLSL_STR(PT_DETAIL_NORMAL_UNIT) R"glsl() uniform sampler2DArray u_detail_normal;
layout(binding = )glsl" PT_GLSL_STR(PT_MATERIAL_GRID_UNIT) R"glsl() uniform usampler2D u_material_grid;
#ifndef PT_VEG
layout(binding = )glsl" PT_GLSL_STR(PT_CANOPY_UNIT) R"glsl() uniform sampler2D u_canopy;
#endif
layout(binding = )glsl" PT_GLSL_STR(PT_TERRAIN_NORMAL_MAP_UNIT) R"glsl() uniform sampler2D u_terrain_normal_map;
uniform float u_layer_size[10];
uniform vec3 u_layer_mean[10];

out vec4 frag_color;
)glsl" PT_GLSL_SKY_COMMON PT_GLSL_CLOUDS R"glsl(
)glsl" PT_GLSL_SHADOW_COMMON PT_GLSL_ROCK_RELIEF R"glsl(
float hash12(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

// Réplica exacta de terrain::hash01 / terrain::value_noise (mesher.cpp): la
// aritmética uint de GLSL es módulo 2^32 igual que la de C++, así que el warp
// de material del shader coincide con el de la malla.
float hash01_int(ivec2 c) {
    uint h = uint(c.x) * 374761393u + uint(c.y) * 668265263u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    return float(h & 0xFFFFFFu) / 16777216.0;
}

float value_noise(vec2 p) {
    vec2 fl = floor(p);
    ivec2 i = ivec2(fl);
    vec2 t = p - fl;
    t = t * t * (3.0 - 2.0 * t);
    float a = hash01_int(i);
    float b = hash01_int(i + ivec2(1, 0));
    float c = hash01_int(i + ivec2(0, 1));
    float d = hash01_int(i + ivec2(1, 1));
    return mix(mix(a, b, t.x), mix(c, d, t.x), t.y);
}

// Copa más próxima en un mosaico de copas de lado 1: xy = pendiente hacia
// fuera del domo, z = altura (1 en la cima, 0 en el hueco), w = azar por copa.
vec4 crown_dome(vec2 p) {
    vec2 base = floor(p) - 1.0;
    float best = 9.0;
    vec2 to_center = vec2(0.0);
    vec2 id = vec2(0.0);
    for (int k = 0; k < 9; ++k) {
        vec2 cell = base + vec2(k % 3, k / 3);
        float h = hash12(cell);
        vec2 d = p - (cell + vec2(h, fract(h * 57.31)));
        float d2 = dot(d, d);
        if (d2 < best) {
            best = d2;
            to_center = d;
            id = cell;
        }
    }
    return vec4(to_center * 1.4, 1.0 - min(best * 2.0, 1.0), fract(hash12(id) * 311.7));
}

)glsl" PT_GLSL_FOREST_FLOOR R"glsl(
// Espejo de terrain::material_warp (chunked_terrain.cpp), mismas constantes.
vec2 material_warp(vec2 w) {
    const float f = )glsl" PT_GLSL_STR(PT_MATERIAL_WARP_FREQ) R"glsl(;
    const float k = )glsl" PT_GLSL_STR(PT_MATERIAL_WARP_AMP) R"glsl(;
    float nx = value_noise(vec2(
        w.x * f + )glsl" PT_GLSL_STR(PT_MATERIAL_WARP_X_OFFSET_X) R"glsl(,
        w.y * f + )glsl" PT_GLSL_STR(PT_MATERIAL_WARP_X_OFFSET_Z) R"glsl()) - 0.5;
    float nz = value_noise(vec2(
        w.x * f + )glsl" PT_GLSL_STR(PT_MATERIAL_WARP_Z_OFFSET_X) R"glsl(,
        w.y * f + )glsl" PT_GLSL_STR(PT_MATERIAL_WARP_Z_OFFSET_Z) R"glsl()) - 0.5;
    return vec2(nx, nz) * 2.0 * k;
}

)glsl" "#ifndef PT_VEG\n" PT_GLSL_GROUND_LAYERS PT_GLSL_STONY_GROUND PT_GLSL_TURF "#endif\n" R"glsl(
// Texturas PBR cercanas. Coste en lecturas de textura por fragmento:
// - caso común (un material, planar): 4 texelFetch R8UI + 2 albedo + 2 normal
//   = 8 (donde el peso antitiling es 0 o 1 solo se hace una de las dos
//   lecturas de cada mapa: 6);
// - peor caso (4 materiales distintos, los 4 de roca triplanar):
//   4 + 4 * (3 ejes * 2 mapas * 2 escalas) = 52, solo en roca escarpada dentro
//   del radio de detalle.
// Todas las lecturas condicionales usan textureGrad con gradientes de mundo
// calculados en flujo uniforme al principio de main: dentro de ramas no
// uniformes las derivadas implícitas de texture() están indefinidas.
// Dosel lejano: tamaño de copa (m), variación de valor entre copas, sombra del
// hueco entre ellas, inclinación de su borde y distancias en que el grano se
// funde (una copa ya no llena un píxel).
const float kCanopyCrownM = 11.0;
const float kCanopyCrownVariety = 0.50;
const float kCanopyGapShade = 0.45;
const float kCanopyDomeTilt = 0.85;
const vec2 kCanopyGrainFadeM = vec2(3000.0, 9000.0);
// Sombreado propio del dosel visto desde lejos: copas con cara de sombra y
// huecos sombreados entre ellas devuelven menos luz que un plano del mismo
// albedo; las apretadas a distinta altura, menos aún, y con varias capas
// solapadas (selva) la luz que vuelve cae otra vez. Medido contra los árboles
// dibujados en el mismo encuadre.
const float kCanopySelfShade = 0.64;
const float kCanopyClosedShade = 0.55;
const float kCanopyStackedShade = 0.76;
const vec2 kCanopyStackedLayers = vec2(1.0, 2.5);
// De lado las copas se tapan los huecos unas a otras y enseñan su cara
// iluminada: ganancia en vista rasante y cenital.
const vec2 kCanopyViewGain = vec2(1.62, 1.06);
// Tono medio de las copas frente al de su hoja: en un dosel abierto manda la
// luz que las atraviesa; en uno apilado, el ambiente azul entre capas.
const vec3 kCanopyOpenTint = vec3(1.06, 1.04, 0.88);
const vec3 kCanopyStackedTint = vec3(0.93, 1.0, 1.15);
// Asimetría del cielo hacia el lado del sol (en caras verticales).
const float kLeafTransmission = 0.50;
const float kSkySunSide = 0.25;
// Luz de relleno sin atmósfera: el rebote del suelo soleado (albedo ~0.12),
// en fracción del sol directo. En un llano abierto el suelo solo ocupa el
// horizonte; dentro de un cráter las paredes iluminadas llenan buena parte de
// la vista y alumbran el fondo en sombra: el relleno crece con la fracción de
// la vista ocupada por relieve (1 − AO de cielo).
const float kAirlessFill = 0.03;
const float kTerrainBounce = 0.80;
const float kHorizonGlow = 0.65;
const float kAirlessBounce = 0.30;
// Estilo cartoon del terreno (feedback 2026-10-30): normal del heightfield
// suavizada y luz del sol en bandas blandas (umbría, media luz, solana) en
// vez del gradiente continuo o del salto de luz por triángulo.
const float kNormalSoften = 4.0;
const float kToonWeight = 0.65;
// Luz envolvente: el terminador baja kToonWrap por debajo de la tangente al
// sol y las umbrías rasantes reciben media luz (sombras claras de cartoon; sin
// esto la nieve de una cara de espaldas quedaba gris oscura).
const float kToonWrap = 0.30;

float toon_diffuse(float n_dot_l) {
    float d = max((n_dot_l + kToonWrap) / (1.0 + kToonWrap), 0.0);
    float bands = 0.50 * smoothstep(0.02, 0.10, d) + 0.50 * smoothstep(0.38, 0.50, d);
    return mix(d, bands, kToonWeight);
}
const float kDetailFadeStartM = 150.0;
const float kDetailFadeEndM = 400.0;
const int kRockLayer = 4;
const int kLastLayer = 9;
const float kTriplanarMaxUp = 0.72;      // |n.y| por debajo => triplanar (roca)

// Antitiling: segunda lectura a otra escala y rotada 35 grados, mezclada por
// ruido.
const mat2 kAntitileRot = mat2(0.819152, 0.573576, -0.573576, 0.819152);
const float kAntitileScale = 0.713;
const vec2 kAntitileOffset = vec2(19.7, 7.3);
const float kAntitileNoiseFreq = 0.17;   // ciclos por tile

struct UvGrad {
    vec2 uv;
    vec2 dx;
    vec2 dy;
};

UvGrad antitile_uv(UvGrad g) {
    return UvGrad(kAntitileRot * (g.uv * kAntitileScale) + kAntitileOffset,
                  kAntitileRot * (g.dx * kAntitileScale),
                  kAntitileRot * (g.dy * kAntitileScale));
}

// Peso de la segunda lectura con contraste: amplias zonas con peso 0 o 1 y
// transiciones cortas, en lugar de un 50 % casi constante.
float antitile_weight(vec2 uv, int layer) {
    float n = value_noise(uv * kAntitileNoiseFreq + vec2(float(layer) * 7.13));
    return smoothstep(0.30, 0.70, n);
}

// Normalización de la mezcla lineal que conserva la varianza (Heitz y Neyret
// 2018, aproximación de primer orden): (a-m)(1-w) + (b-m)w pierde contraste
// en w=0.5; dividir por sqrt((1-w)^2 + w^2) lo restituye.
float variance_norm(float w) {
    return inversesqrt((1.0 - w) * (1.0 - w) + w * w);
}

vec3 sample_albedo(UvGrad g, int layer) {
    float w = antitile_weight(g.uv, layer);
    UvGrad r = antitile_uv(g);
    if (w >= 1.0) {
        return textureGrad(u_detail_albedo, vec3(r.uv, float(layer)),
                           r.dx, r.dy).rgb;
    }
    vec3 a = textureGrad(u_detail_albedo, vec3(g.uv, float(layer)),
                         g.dx, g.dy).rgb;
    if (w <= 0.0) return a;
    vec3 b = textureGrad(u_detail_albedo, vec3(r.uv, float(layer)),
                         r.dx, r.dy).rgb;
    vec3 mean = u_layer_mean[layer];
    vec3 blended = mean + ((a - mean) * (1.0 - w) + (b - mean) * w)
                        * variance_norm(w);
    return max(blended, vec3(0.0));
}

// Normal tangente en el marco (u, v) de la proyección. La imagen se sube sin
// voltear (fila 0 = arriba = v pequeña) y el verde de la convención OpenGL
// apunta hacia arriba de la imagen, es decir, hacia -v: se invierte y.
vec3 decode_normal(vec4 texel) {
    vec3 n = texel.xyz * 2.0 - 1.0;
    return vec3(n.x, -n.y, n.z);
}

vec3 sample_tangent_normal(UvGrad g, int layer) {
    float w = antitile_weight(g.uv, layer);
    UvGrad r = antitile_uv(g);
    // La lectura rotada perturba en su propio marco: se devuelve al marco
    // (u, v) con la rotación inversa antes de mezclar.
    if (w >= 1.0) {
        vec3 b = decode_normal(textureGrad(u_detail_normal,
                                           vec3(r.uv, float(layer)), r.dx, r.dy));
        return normalize(vec3(transpose(kAntitileRot) * b.xy, b.z));
    }
    vec3 a = decode_normal(textureGrad(u_detail_normal,
                                       vec3(g.uv, float(layer)), g.dx, g.dy));
    if (w <= 0.0) return normalize(a);
    vec3 b = decode_normal(textureGrad(u_detail_normal,
                                       vec3(r.uv, float(layer)), r.dx, r.dy));
    b.xy = transpose(kAntitileRot) * b.xy;
    vec2 xy = (a.xy * (1.0 - w) + b.xy * w) * variance_norm(w);
    float z = max(mix(a.z, b.z, w), 1e-3);
    return normalize(vec3(xy, z));
}

UvGrad project_uv(vec2 p, vec2 dpdx, vec2 dpdy, float inv_tile) {
    return UvGrad(p * inv_tile, dpdx * inv_tile, dpdy * inv_tile);
}

// Whiteout por eje (Ben Golus, "Normal Mapping for a Triplanar Shader"): la
// normal base se reordena al marco de cada proyección (u, v, eje), se suman
// las pendientes, la componente del eje se multiplica, y se vuelve al marco
// de mundo con el reordenamiento inverso. abs(t.z) * base.eje toma el signo de
// la cara, así que sirve para las dos caras de cada eje.
vec3 whiteout_y(vec3 t, vec3 base) { // proyección XZ: u = +x, v = +z
    return vec3(t.x + base.x, abs(t.z) * base.y, t.y + base.z);
}
vec3 whiteout_x(vec3 t, vec3 base) { // proyección ZY: u = +z, v = +y
    return vec3(abs(t.z) * base.x, t.y + base.y, t.x + base.z);
}
vec3 whiteout_z(vec3 t, vec3 base) { // proyección XY: u = +x, v = +y
    return vec3(t.x + base.x, t.y + base.y, abs(t.z) * base.z);
}

void sample_layer_detail(int layer, vec3 base_normal, vec3 dpdx, vec3 dpdy,
                         out vec3 ratio, out vec3 detail_normal) {
    float inv_tile = 1.0 / max(u_layer_size[layer], 0.01);
    vec3 inv_mean = 1.0 / max(u_layer_mean[layer], vec3(0.03));
    vec3 p = v_world_pos;
    bool triplanar = layer == kRockLayer && abs(base_normal.y) < kTriplanarMaxUp;
    if (!triplanar) {
        UvGrad gy = project_uv(p.xz, dpdx.xz, dpdy.xz, inv_tile);
        ratio = sample_albedo(gy, layer) * inv_mean;
        detail_normal = normalize(whiteout_y(
            sample_tangent_normal(gy, layer), base_normal));
        return;
    }

    vec3 w = pow(abs(base_normal), vec3(4.0));
    w /= max(w.x + w.y + w.z, 1e-4);
    UvGrad gx = project_uv(p.zy, dpdx.zy, dpdy.zy, inv_tile);
    UvGrad gy = project_uv(p.xz, dpdx.xz, dpdy.xz, inv_tile);
    UvGrad gz = project_uv(p.xy, dpdx.xy, dpdy.xy, inv_tile);
    ratio = (sample_albedo(gx, layer) * w.x
           + sample_albedo(gy, layer) * w.y
           + sample_albedo(gz, layer) * w.z) * inv_mean;
    detail_normal = normalize(
        whiteout_x(sample_tangent_normal(gx, layer), base_normal) * w.x
      + whiteout_y(sample_tangent_normal(gy, layer), base_normal) * w.y
      + whiteout_z(sample_tangent_normal(gz, layer), base_normal) * w.z);
}

// dpdx/dpdy: gradientes de pantalla de la posición de mundo, calculados en
// flujo uniforme. Las UV son lineales en la posición, así que sus gradientes
// salen de proyectarlos igual que la propia posición.
void terrain_detail(vec3 base_normal, float dist_cam, vec3 dpdx, vec3 dpdy,
                    out vec3 ratio, out vec3 detail_normal) {
    ratio = vec3(1.0);
    detail_normal = base_normal;
    float fade = 1.0 - smoothstep(kDetailFadeStartM, kDetailFadeEndM, dist_cam);
    if (u_detail_enabled == 0 || fade <= 0.0) return; // cero fetches lejos/fallback

    vec2 world = v_world_pos.xz + material_warp(v_world_pos.xz);
    ivec2 grid_size = textureSize(u_material_grid, 0);
    vec2 grid = (world / (2.0 * u_terrain_half) + 0.5)
              * vec2(grid_size - 1);
    ivec2 p0 = clamp(ivec2(floor(grid)), ivec2(0), grid_size - 1);
    ivec2 p1 = min(p0 + ivec2(1), grid_size - 1);
    uvec4 layers = uvec4(texelFetch(u_material_grid, p0, 0).r,
                         texelFetch(u_material_grid, ivec2(p1.x, p0.y), 0).r,
                         texelFetch(u_material_grid, ivec2(p0.x, p1.y), 0).r,
                         texelFetch(u_material_grid, p1, 0).r);
    layers = min(layers, uvec4(kLastLayer)); // nunca fuera de los arrays
    vec2 f = clamp(grid - vec2(p0), 0.0, 1.0);
    vec4 weights = vec4((1.0-f.x)*(1.0-f.y), f.x*(1.0-f.y),
                        (1.0-f.x)*f.y, f.x*f.y);

    vec3 r0, n0;
    sample_layer_detail(int(layers.x), base_normal, dpdx, dpdy, r0, n0);
    vec3 mixed_ratio = r0;
    vec3 mixed_normal = n0;
    if (!all(equal(layers, uvec4(layers.x)))) {
        vec3 r1, n1, r2, n2, r3, n3;
        sample_layer_detail(int(layers.y), base_normal, dpdx, dpdy, r1, n1);
        sample_layer_detail(int(layers.z), base_normal, dpdx, dpdy, r2, n2);
        sample_layer_detail(int(layers.w), base_normal, dpdx, dpdy, r3, n3);
        mixed_ratio = r0*weights.x + r1*weights.y
                    + r2*weights.z + r3*weights.w;
        mixed_normal = normalize(n0*weights.x + n1*weights.y
                               + n2*weights.z + n3*weights.w);
    }
    // La intensidad puede pasar de 1 en el albedo (exagera el contraste); la
    // normal se queda en [0, 1] para no extrapolar más allá del mapa.
    float strength = clamp(u_detail_intensity, 0.0, 1.5) * fade;
    ratio = clamp(mix(vec3(1.0), mixed_ratio, strength),
                  vec3(0.25), vec3(4.0));
    detail_normal = normalize(mix(base_normal, mixed_normal,
                                  min(strength, 1.0)));
}

void main() {
    // Sombreado del terreno: el sombreado suave emplea el normal map continuo
    // del heightfield completo (calculado en CPU con Scharr 3x3) y color suave
    // interpolado entre vértices (v_color_smooth).
    // Con u_smooth_blend == 0 (vegetación) o u_smooth_shading == 0 (toggle debug),
    // se mantiene el sombreado flat por triángulo (derivadas dFdx/dFdy) y v_color.
    v_world_pos = v_rel_pos + u_camera_pos;
    float dist_cam = length(v_rel_pos);

    // Gradientes de pantalla en flujo uniforme: sirven a la normal plana, al
    // normal map y a todas las lecturas textureGrad del detalle.
    vec3 dpdx = dFdx(v_rel_pos);
    vec3 dpdy = dFdy(v_rel_pos);
    vec3 n_flat = normalize(cross(dpdx, dpdy));

    ivec2 norm_size = textureSize(u_terrain_normal_map, 0);
    vec2 norm_grid = (v_world_pos.xz / (2.0 * u_terrain_half) + 0.5) * vec2(norm_size - 1);
    vec2 norm_uv = (norm_grid + 0.5) / vec2(norm_size);
    // Gradientes ×kNormalSoften (≈ 2 mips más): la normal lee el relieve a
    // ~10 m y no la arruga de cada celda; formas simples de estilo cartoon.
    // En mundos con aristas netas (estratos, dunas, cráteres, coladas) se lee
    // el normal map a resolución nativa.
    float sharp = max(u_airless, u_sharp_relief);
    float soften = mix(kNormalSoften, 1.0, sharp);
    vec2 norm_dx = dpdx.xz * soften / (2.0 * u_terrain_half);
    vec2 norm_dy = dpdy.xz * soften / (2.0 * u_terrain_half);
    vec2 n_xz = textureGrad(u_terrain_normal_map, norm_uv, norm_dx, norm_dy).rg;
    float n_y = sqrt(max(0.0, 1.0 - dot(n_xz, n_xz)));
    vec3 n_map = normalize(vec3(n_xz.x, n_y, n_xz.y));

    float blend = (u_smooth_shading != 0) ? u_smooth_blend : 0.0;
    // Fondo sumergido (iter. 10): bajo el mar el lecho se sombrea suave y sin
    // exagerar sus caras; el agua somera lo deja ver casi entero y las caras
    // del LOD (10-40 m, alineadas con la rejilla) competían con las facetas
    // del propio mar. La faceta del agua la pone su superficie, no el fondo.
    float underwater = smoothstep(0.05, 0.60, u_sea_level - v_world_pos.y);
    blend = max(blend, underwater);
    vec3 normal = normalize(mix(n_flat, n_map, blend));
    // Iter. 10: la exageración no tumba una cara bajo la horizontal. En las
    // aristas (cara muy distinta de su ladera media) la normal acababa mirando
    // al suelo, sin cielo ni sol: una raya negra a lo largo de la cresta.
    normal = normalize(vec3(normal.x, max(normal.y, min(n_flat.y, 0.25)), normal.z));
    vec3 albedo = mix(v_color, v_color_smooth, blend);
    float sand = 1.0; // arena suelta en el píxel (1 fuera del erg)
#ifndef PT_VEG
    if (u_layers_enabled != 0) {
        float footprint = max(length(dpdx), length(dpdy)); // m por píxel
        albedo = ground_layers(albedo, v_world_pos, normal, footprint, sand);
    }
    if (u_turf > 0.0 && blend > 0.0 && underwater < 0.5) {
        float herb = u_turf * blend * turf_amount(albedo);
        if (herb > 0.01) {
            albedo = turf(albedo, v_world_pos, max(length(dpdx), length(dpdy)), herb, normal);
        }
    }
    // Dosel lejano: donde los árboles ya no se dibujan, el suelo toma el color
    // de las copas que tiene encima (la misma población que de cerca, a 8 m por
    // texel) con su relieve: copas abombadas que reciben el sol por su lado y
    // huecos en sombra. Solo sobre la superficie del terreno, nunca en el zócalo.
    if (v_canopy_far > 0.0 && u_smooth_blend > 0.0) {
        vec4 c = texture(u_canopy, v_world_pos.xz / (2.0 * u_terrain_half) + 0.5);
        float weight = smoothstep(0.04, 0.60, c.a) * v_canopy_far * u_smooth_blend;
        float cover = min(c.a, 1.0);
        float stacked = smoothstep(kCanopyStackedLayers.x, kCanopyStackedLayers.y, c.a);
        float value = mix(kCanopySelfShade, kCanopyClosedShade, smoothstep(0.5, 1.0, cover))
                    * mix(1.0, kCanopyStackedShade, stacked);
        float steep = clamp((u_camera_pos.y - v_world_pos.y) / max(dist_cam, 1.0), 0.0, 1.0);
        value *= mix(kCanopyViewGain.x, kCanopyViewGain.y, steep);
        float grain = 1.0 - smoothstep(kCanopyGrainFadeM.x, kCanopyGrainFadeM.y, dist_cam);
        if (weight > 0.0 && grain > 0.0) {
            vec4 crown = crown_dome(v_world_pos.xz / kCanopyCrownM);
            value *= 1.0 + grain * (kCanopyCrownVariety * (crown.w - 0.5)
                                    - kCanopyGapShade * (0.55 - crown.z));
            normal = normalize(normal + vec3(crown.x, 0.0, crown.y)
                                            * (kCanopyDomeTilt * grain * weight));
        }
        albedo = mix(albedo, c.rgb * mix(kCanopyOpenTint, kCanopyStackedTint, stacked) * value, weight);
    }
#endif
    // Lecho marino (iter. 10): color continuo por calado, el mismo degradado
    // que Palette::ground da a Material::Seabed (kSeaDepthRange = 25 m) sin el
    // moteado por vértice. Interpolado en las caras del LOD, ese moteado se
    // veía a través del agua somera como un damero alineado con la rejilla.
    vec3 seabed = mix(vec3(0.55, 0.53, 0.38), vec3(0.33, 0.36, 0.30),
                      clamp((u_sea_level - v_world_pos.y) / 25.0, 0.0, 1.0));
    albedo = mix(albedo, seabed, underwater);

    // Sin detalle (desactivado, lejos o sin assets) devuelve ratio 1 y la
    // normal base: el resultado es idéntico al render solo-paleta.
    vec3 detail_ratio;
    vec3 detail_normal;
    terrain_detail(normal, dist_cam, dpdx, dpdy, detail_ratio, detail_normal);
    albedo *= detail_ratio;
    normal = detail_normal;

#ifndef PT_VEG
    // Hojarasca bajo las copas (nunca en el zócalo ni bajo el agua).
    if (u_smooth_blend > 0.5 && underwater < 0.5 && dist_cam < 400.0) {
        float cover = texture(u_canopy, v_world_pos.xz / (2.0 * u_terrain_half) + 0.5).a;
        albedo = forest_floor(albedo, v_world_pos, cover, n_map.y, dist_cam);
    }
#endif

    // Rizaduras eólicas a corta distancia en el erg (perpendiculares al viento,
    // λ ≈ 0.55 m): solo sobre barlovento y crestas tendidas; las caras de
    // avalancha se alisan por gravedad y el reg no tiene arena que rizar.
    if (u_sand_ripples > 0.5 && u_smooth_blend > 0.5 && dist_cam < 110.0) {
        float rfade = (1.0 - smoothstep(18.0, 110.0, dist_cam))
                    * smoothstep(0.84, 0.94, normal.y) * sand;
        if (rfade > 0.0) {
            vec2 wdir = length(u_wind_dir.xz) > 1e-3 ? normalize(u_wind_dir.xz) : vec2(1.0, 0.0);
            vec2 wperp = vec2(-wdir.y, wdir.x);
            float along = dot(v_world_pos.xz, wdir);
            float across = dot(v_world_pos.xz, wperp);
            float warp = 2.4 * value_noise(vec2(along * 0.18, across * 0.32))
                       + 0.9 * value_noise(vec2(along * 0.65, across * 0.85));
            float phase = along * 10.5 + warp;
            float slope_r = cos(phase) * 0.065 * rfade;
            normal = normalize(normal + vec3(wdir.x * slope_r, 0.0, wdir.y * slope_r));
        }
    }
    // Micro-regolito a ras de suelo en cuerpos sin atmósfera (Luna): grano
    // submétrico fino que la malla de 2.4 m no resuelve, desvanecido al alejarse.
    if (u_airless > 0.5 && u_smooth_blend > 0.5 && dist_cam < 80.0) {
        float mfade = 1.0 - smoothstep(10.0, 80.0, dist_cam);
        if (mfade > 0.0) {
            vec2 p = v_world_pos.xz;
            mat2 rot = mat2(0.80, -0.60, 0.60, 0.80);
            vec2 q = rot * p;
            float e = 0.14;
            float h0 = 0.55 * value_noise(p * 2.1) + 0.45 * value_noise(q * 5.3 + vec2(13.7, -5.2));
            float hx = 0.55 * value_noise((p + vec2(e, 0.0)) * 2.1)
                     + 0.45 * value_noise((rot * (p + vec2(e, 0.0))) * 5.3 + vec2(13.7, -5.2));
            float hz = 0.55 * value_noise((p + vec2(0.0, e)) * 2.1)
                     + 0.45 * value_noise((rot * (p + vec2(0.0, e))) * 5.3 + vec2(13.7, -5.2));
            vec2 g = vec2(hx - h0, hz - h0) * (0.030 * mfade / e);
            normal = normalize(normal - vec3(g.x, 0.0, g.y));
            albedo *= 1.0 + (h0 - 0.5) * 0.10 * mfade;
        }
    }

    float rock = 0.0;
#ifndef PT_VEG
    // Pavimento de piedras: suelo tendido y, en el erg, solo donde no hay arena.
    if (u_stony_ground > 0.0 && u_smooth_blend > 0.5) {
        float ground = u_stony_ground * smoothstep(0.80, 0.93, n_map.y)
                     * (u_sand_ripples > 0.5 ? 1.0 - sand : 1.0);
        albedo *= stony_ground(v_world_pos, dist_cam, max(length(dpdx), length(dpdy)), ground, normal);
    }
    // Roca desnuda: ladera empinada sin verde ni nieve. Ni la arena suelta ni
    // el regolito se agrietan. La pendiente es la de la ladera (n_map): con la
    // de la cara, cada triángulo recibía otra dosis y la roca salía facetada.
    rock = blend * (1.0 - u_airless) * (1.0 - u_sand_ripples) * (1.0 - underwater)
               * (1.0 - smoothstep(0.70, 0.86, n_map.y))
               * (1.0 - smoothstep(0.02, 0.07, albedo.g - max(albedo.r, albedo.b)))
               * (1.0 - smoothstep(0.58, 0.72, dot(albedo, vec3(0.2126, 0.7152, 0.0722))));
    if (rock > 0.01) {
        albedo *= rock_relief(v_world_pos, dist_cam, rock, n_map, u_has_strata == 0, normal);
    }
#endif

    // Iluminación de exterior: sol cálido + ambiente hemisférico (las caras
    // que miran al cielo reciben azul frío; las que miran al suelo, rebote
    // verdoso cálido). Mucho más natural que un ambient constante.
    // Rebalance sol/ambiente (feedback 2026-07-08 "luces"): menos ambiente
    // plano (0.50->0.34) y sol más fuerte (0.72->1.15, supera 1 → lo comprime
    // el ACES) → más contraste y volumen, menos look lavado. El hemisférico
    // (cielo frío arriba, rebote cálido abajo) se mantiene.
    vec3 sun_color = u_sun_rgb;
    float n_dot_l = dot(normal, u_sun_dir);
    float diffuse = mix(max(n_dot_l, 0.0), toon_diffuse(n_dot_l), blend);
    // Sin aire no hay luz difusa que envuelva el terminador: Lambert puro; en
    // mundos de aristas netas (dunas, cañón, volcán) se conserva el gradiente
    // continuo para separar las caras de avalancha y cantiles. En la roca, las
    // bandas convertirían cada resalte fino en una mota.
    diffuse = mix(diffuse, max(n_dot_l, 0.0), max(max(u_airless, 0.75 * u_sharp_relief), 0.8 * rock));
    float sky_facing = normal.y * 0.5 + 0.5;
    vec3 hemi = mix(u_ambient_ground_rgb, u_ambient_sky_rgb, sky_facing);
    // Cielo direccional: la bóveda del lado del sol (aureola de Mie) es más
    // luminosa que la opuesta. Las caras en sombra se separan por su
    // orientación y no solo por su inclinación (antes una umbría entera era
    // un único gris). El peso crece con la pendiente (|normal.xz|). Del lado
    // opuesto solo resta al 40 %: con la asimetría completa las umbrías
    // cercanas de pradera perdían un 25 % y quedaban en oliva casi negro.
    vec2 sun_h = normalize(u_sun_dir.xz + vec2(1e-5));
    float sun_side = dot(normal.xz, sun_h);
    hemi *= 1.0 + kSkySunSide * max(sun_side, 0.4 * sun_side);
    // Iluminación precomputada (sol fijo): la SOMBRA arrojada (v_light.x) atenúa
    // el sol — una montaña oscurece a su vecina; el AO de cielo (v_light.y)
    // atenúa el ambiente hemisférico — valles y pies de acantilado se asientan.
    // La sombra conserva el ambiente: una ladera en sombra la ilumina el cielo,
    // no queda negra.
    // Sombra en tiempo real (CSM): árboles, rocas y relieve fino a escala de
    // texel; se queda con la más oscura de las dos dentro del alcance de las
    // cascadas y, más allá, csm_visibility vale 1 y manda la precomputada
    // (las montañas siguen sombreando los valles lejanos). Solo se consulta
    // donde el sol llega: en las caras de espaldas diffuse ya es 0.
    // El lecho sumergido no consulta las cascadas: casi llano y a incidencia
    // rasante, el texel de 5-10 m de la cascada lejana daba acné en escalera
    // que el agua somera dejaba ver como damero. Bajo el agua basta la sombra
    // precomputada del relieve (la luz llega difusa por el oleaje).
    float sun_vis = v_light.x;
    if (diffuse > 0.0 && underwater < 0.5) {
        sun_vis = min(sun_vis, csm_visibility(v_world_pos, n_flat))
                * cloud_shadow(v_world_pos);
    }
    // Ambiente 0.55 (antes 0.34): con sombras en tiempo real la cara en
    // sombra solo recibe cielo, y a 0.34 los sotobosques quedaban casi
    // negros. Sombra azulada y legible, como la luz de exterior de un juego.
    // Iter. 10: ambiente 0.60 y el AO de cielo deja un suelo de 0.30 (rebote de
    // las laderas de enfrente): las umbrías junto a la cámara eran casi negras.
    float sky_ao = mix(0.30 + 0.70 * v_light.y, 1.0, underwater);
    // Sin atmósfera no hay cielo que ilumine: la sombra solo recibe el rebote
    // del regolito soleado de alrededor y el sol llega blanco, sin enrojecer.
    float bounce = kAirlessFill + kAirlessBounce * (1.0 - v_light.y);
    vec3 ambient = mix(0.60 * hemi * sky_ao, vec3(bounce), u_airless);
    // Terreno: lo que el relieve tapa del cielo no es negro, son laderas de
    // enfrente al sol que devuelven luz; y una pared mira al horizonte, más
    // claro y menos azul que el cenit.
    vec3 terrain_bounce = kTerrainBounce * (1.0 - v_light.y) * u_ambient_ground_rgb;
    vec3 horizon_glow = kHorizonGlow * (1.0 - abs(normal.y)) * sky_ao
                      * mix(u_ambient_sky_rgb, vec3(0.70), 0.6);
    ambient += blend * (1.0 - u_airless) * (1.0 - underwater)
             * (terrain_bounce + horizon_glow);
    vec3 sun_c = mix(sun_color, vec3(1.0), u_airless);
    vec3 lit = albedo * (ambient + 1.15 * diffuse * sun_c * sun_vis);
#ifdef PT_VEG
    // Hoja translúcida: la cara de espaldas al sol recibe lo que atraviesa la
    // copa (una hoja transmite cerca del 20 %, sobre todo verde y amarillo).
    // No consulta la sombra: quien la proyecta es la propia copa iluminada.
    // Solo el follaje (verde dominante): corteza, flor y madera no.
    float leaf = smoothstep(0.02, 0.10, (v_color.g - max(v_color.r, v_color.b))
                                        / max(v_color.g, 1e-3));
    lit += albedo * vec3(1.05, 1.15, 0.45) * sun_c
         * (kLeafTransmission * leaf * max(-n_dot_l, 0.0));
#endif

    // Textura procedural sutil en dos escalas (~1.5 m y ~9 m), solo en el
    // sombreado suave: con facetas el color por cara ya da la variación y el
    // ruido dentro de la cara la desdibujaría. Se atenúa de lejos y a partir
    // de ahí ni se calcula (8 hashes por píxel que no se ven).
    float tex_fade = exp(-dist_cam * 0.0035) * blend;
    if (tex_fade > 0.02) {
        float tex = 0.55 * value_noise(v_world_pos.xz * 0.65)
                  + 0.45 * value_noise(v_world_pos.xz * 0.11);
        lit *= 1.0 + (tex - 0.5) * 0.10 * tex_fade;
    }

    // Perspectiva aérea en HDR lineal y después el tonemap común (la luz del
    // sol aporta >1 en las caras iluminadas: ACES comprime ese rango).
    vec3 color = tonemap(apply_atmosphere(lit, u_camera_pos, v_world_pos));

    frag_color = vec4(color, 1.0);
}
)glsl"

constexpr const char* kTerrainFrag = "#version 460 core\n" PT_GLSL_TERRAIN_FRAG_BODY;
// Variante de la vegetación instanciada: mismo sombreado, pero sin las
// entradas que la vegetación deja constantes (color suave, ladera de
// referencia, luz precomputada y dosel lejano). El vértice solo exporta
// posición y color: 6 componentes en vez de 18.
constexpr const char* kVegFrag = "#version 460 core\n#define PT_VEG 1\n" PT_GLSL_TERRAIN_FRAG_BODY;

// Vegetación instanciada: giro Y + escala + traslación por instancia.
// Su fragment es kVegFrag (el del terreno con las entradas constantes fuera).
constexpr const char* kVegVert = R"glsl(
#version 460 core
layout (location = 0) in vec3 a_pos;
layout (location = 1) in vec3 a_color;
layout (location = 2) in vec4 i_pos_scale; // xyz posición, w escala
layout (location = 3) in vec4 i_tint_yaw;  // rgb tinte, w giro (rad)

uniform mat4 u_view;
uniform mat4 u_proj;
uniform vec3 u_camera_pos;

out vec3 v_rel_pos; // posición respecto a la cámara
flat out vec3 v_color;
)glsl" PT_GLSL_VEG_FAR_FADE PT_GLSL_UNDERSTORY_FADE PT_GLSL_VEG_WIND R"glsl(

// Sin pliegue junto a la cámara (feedback 2026-10-30): el jugador atraviesa
// árboles y rocas sin que encojan.
void main() {
    float c = cos(i_tint_yaw.w);
    float s = sin(i_tint_yaw.w);
    vec3 p = a_pos * (i_pos_scale.w * veg_far_fade(i_pos_scale.xyz) * understory_fade(i_pos_scale.xyz));
    p = vec3(c * p.x - s * p.z, p.y, s * p.x + c * p.z);
    p += wind_sway(p, i_pos_scale.xyz);
    v_rel_pos = p + (i_pos_scale.xyz - u_camera_pos);
    p += i_pos_scale.xyz;
    // Sin color suave, ladera de referencia, luz precomputada ni dosel
    // lejano: kVegFrag los toma constantes.
    v_color = a_color * i_tint_yaw.rgb;
    gl_Position = u_proj * u_view * vec4(p, 1.0);
}
)glsl";

// Césped (veg/grass_field): planos de brizna con VIENTO y desvanecido por
// distancia. El fade lo hace el shader cada frame (encoge la altura con la
// lejanía) — así no hay "pop" cuando el campo se reconstruye al moverse: las
// briznas del borde ya están a altura cero. a_pos.y (0 raíz → ~1 punta) manda
// cuánto se dobla con el viento y cuánto encoge.
constexpr const char* kGrassVert = R"glsl(
#version 460 core
layout (location = 0) in vec3 a_pos;   // esquina del card (x ancho, y 0..1, z)
layout (location = 1) in vec3 a_uv;    // color del vértice = (u, v, 0): UV del card
layout (location = 2) in vec4 i_pos_scale; // xyz raíz en mundo, w altura (m)
layout (location = 3) in vec4 i_tint_yaw;  // rgb tinte, w giro (rad)

uniform mat4 u_view;
uniform mat4 u_proj;
uniform vec3 u_camera_pos;
uniform float u_time;
uniform float u_grass_fade_start; // m: empieza a encoger
uniform float u_grass_fade_end;   // m: altura cero (fin del césped)

out vec3 v_rel_pos; // posición respecto a la cámara
out vec2 v_uv;
flat out vec3 v_tint;

void main() {
    float c = cos(i_tint_yaw.w);
    float s = sin(i_tint_yaw.w);
    vec3 root = i_pos_scale.xyz;

    // Solo la ALTURA escala por zona; el ancho del card queda fijo (~0.5 m).
    vec3 local = vec3(a_pos.x, a_pos.y * i_pos_scale.w, a_pos.z);
    local = vec3(c * local.x - s * local.z, local.y, s * local.x + c * local.z);

    float up = clamp(a_pos.y, 0.0, 1.0);
    float dist = length(root.xz - u_camera_pos.xz);
    float fade = clamp((u_grass_fade_end - dist)
                       / max(u_grass_fade_end - u_grass_fade_start, 1.0), 0.0, 1.0);

    // Viento: ola por el campo + racha lenta; la punta se dobla en cuadrático.
    vec2 wind_dir = vec2(0.80, 0.60);
    float wave = sin(u_time * 1.7 + root.x * 0.16 + root.z * 0.13);
    float gust = 0.5 + 0.5 * sin(u_time * 0.45 + root.x * 0.02 - root.z * 0.015);
    float bend = (0.12 + 0.14 * gust) * up * up * i_pos_scale.w
               * (0.55 + 0.45 * wave);
    vec3 wind = vec3(wind_dir.x, 0.0, wind_dir.y) * bend;

    // El fade encoge el card hasta cero con la distancia: sin "pop" al
    // reconstruir el disco (el borde ya está a tamaño ~0).
    vec3 blade = (local + wind) * fade;
    vec3 world = root + blade;
    v_rel_pos = blade + (root - u_camera_pos);
    v_uv = a_uv.xy;
    v_tint = i_tint_yaw.rgb;
    gl_Position = u_proj * u_view * vec4(world, 1.0);
}
)glsl";

constexpr const char* kGrassFrag = R"glsl(
#version 460 core
in vec3 v_rel_pos;
in vec2 v_uv;
flat in vec3 v_tint;

uniform vec3 u_camera_pos;

out vec4 frag_color;
)glsl" PT_GLSL_SKY_COMMON PT_GLSL_CLOUDS R"glsl(
)glsl" PT_GLSL_SHADOW_COMMON R"glsl(
float hash(float n) { return fract(sin(n) * 43758.5453); }

// Borde de brizna con cobertura por muestra: un discard corta el píxel entero
// y el MSAA no puede suavizarlo.
void cut_blade(float inside, float width) {
    if (gl_NumSamples <= 1) {
        if (inside < 0.0) discard;
        return;
    }
    float cover = clamp(inside / max(width, 1e-4) + 0.5, 0.0, 1.0);
    int lit_samples = int(round(cover * float(gl_NumSamples)));
    if (lit_samples == 0) discard;
    gl_SampleMask[0] = (1 << lit_samples) - 1;
}

void main() {
    vec3 v_world_pos = v_rel_pos + u_camera_pos;
    // Derivadas antes de cualquier discard: después quedan indefinidas y el
    // contorno de la brizna salía con píxeles oscuros.
    vec3 normal = normalize(cross(dFdx(v_rel_pos), dFdy(v_rel_pos)));
    vec2 uv_width = fwidth(v_uv);
    // Briznas procedurales dentro del card: u se reparte en columnas; cada
    // columna es una brizna que afina hacia arriba y tiene su propia altura.
    // Fuera de la brizna se DESCARTA el fragmento → césped denso sin geometría.
    const float cols = 4.0;
    float x = v_uv.x * cols;
    float cell = floor(x);
    float fx = fract(x);
    float r = hash(cell + 3.17);
    float center = 0.5 + (r - 0.5) * 0.5;
    // Brizna FINA con hueco entre columnas: media anchura ~0.13 en la raíz
    // afina a ~0.02 en la punta (antes 0.32 llenaba el card entero -> se veía
    // como una tarjeta sólida, no como hierba).
    // Estilo low-poly: cada brizna es un triángulo ancho que acaba en punta.
    float top = 0.5 + 0.5 * hash(cell + 9.1);       // altura de cada brizna
    float half_w = 0.32 * (1.0 - v_uv.y / top);
    cut_blade(half_w - abs(fx - center), uv_width.x * cols + 0.32 * uv_width.y / top);

    vec3 root_c = vec3(0.19, 0.34, 0.13);
    vec3 tip_c = vec3(0.42, 0.58, 0.26);
    vec3 col = mix(root_c, tip_c,
                   clamp(v_uv.y / max(top, 0.05), 0.0, 1.0)) * v_tint;

    float diffuse = max(abs(dot(normal, u_sun_dir)), 0.0); // hoja fina: 2 caras
    // Solo receptora de la CSM (no proyecta): normal offset hacia arriba,
    // la brizna es fina y de doble cara.
    float sun_vis = csm_visibility(v_world_pos, vec3(0.0, 1.0, 0.0))
                  * cloud_shadow(v_world_pos);
    vec3 lit = col * (0.55 + 1.10 * diffuse * sun_vis); // mismo rebalance que el terreno
    frag_color = vec4(tonemap(apply_atmosphere(lit, u_camera_pos, v_world_pos)), 1.0);
}
)glsl";

} // namespace render

// Agua (mar, ríos y lagos): bloque propio, usa PT_GLSL_SKY_COMMON.
#include "render/water_shaders.h"

namespace render {

// Pase de cielo (C4-L4): triángulo fullscreen sin VBO (gl_VertexID) que pinta
// el gradiente atmosférico y el disco solar. Se dibuja con el depth test
// desactivado antes del mundo; también hace de fondo durante la generación.
constexpr const char* kSkyVert = R"glsl(
#version 460 core
out vec2 v_ndc;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2) * 2.0 - 1.0;
    v_ndc = p;
    gl_Position = vec4(p, 0.0, 1.0);
}
)glsl";

constexpr const char* kSkyFrag = R"glsl(
#version 460 core
in vec2 v_ndc;

uniform mat4 u_inv_vp; // inversa de proj * rotación de view: NDC → dir de mundo
uniform vec3 u_camera_pos;

out vec4 frag_color;
)glsl" PT_GLSL_SKY_COMMON PT_GLSL_CLOUDS R"glsl(
// Disco solar de radio aparente real (0.27°) con oscurecimiento del limbo
// (ley lineal, u = 0.6): radiancia E_sol / Ω atenuada por la misma
// transmitancia que ilumina la escena. Tras ACES satura a blanco; el borde se
// suaviza en el último 15 % del radio (≈ medio píxel a 1080p).
vec3 sun_disc(vec3 dir) {
    float r = length(cross(dir, u_sun_dir)) / u_sun_angular_radius;
    if (r >= 1.0 || dot(dir, u_sun_dir) <= 0.0) {
        return vec3(0.0);
    }
    float limb = 1.0 - 0.6 * (1.0 - sqrt(1.0 - r * r));
    float edge = 1.0 - smoothstep(0.85, 1.0, r);
    float solid_angle = 3.14159265 * u_sun_angular_radius * u_sun_angular_radius;
    return (kSunIrradiance / solid_angle) * sun_transmittance(u_camera_pos.y)
         * (limb * edge);
}

void main() {
    vec4 p = u_inv_vp * vec4(v_ndc, 1.0, 1.0);
    vec3 dir = normalize(p.xyz / p.w);

    vec3 radiance;
    if (u_airless > 0.5) {
        // Sin atmósfera: cielo negro con el disco solar, y bajo el horizonte
        // (más allá del recorte) tampoco hay mar.
        radiance = dir.y >= 0.0 ? sun_disc(dir) : vec3(0.0);
    } else if (dir.y >= 0.0) {
        vec4 cloud = cloud_layer(dir);
        radiance = mix(sky_color(dir) + sun_disc(dir), cloud.rgb, cloud.a);
    } else {
        // OCÉANO INFINITO bajo el horizonte: la malla del mar acaba en el far
        // plane (o en su borde a ±20 km) — sin esto, el corte geométrico se
        // ve contra el cielo. Mismo modelo que kWaterFrag a distancia: fondo
        // abisal (Beer-Lambert ya saturado → color profundo), normal vertical
        // (difusa = altura del sol) y reflejo rasante del cielo, con la misma
        // perspectiva aérea hasta el punto de corte con el mar.
        float dist = max(u_camera_pos.y, 1.0) / max(-dir.y, 1e-4);
        bool plain_here = dot(u_horizon_ground, vec3(1.0)) > 0.0;
        if (plain_here && dot(u_open_sea.xy, u_open_sea.xy) > 0.0) {
            // Recorte de costa: llanura hacia tierra adentro, mar hacia fuera.
            plain_here = beyond_is_land(u_camera_pos.xz + dir.xz * dist);
        }
        if (plain_here) {
            // Recorte de tierra firme sin mar: la llanura continúa bajo el
            // horizonte. Albedo difuso con el mismo sol y ambiente que el
            // terreno, con la perspectiva aérea hasta el punto de corte.
            vec3 plain = u_horizon_ground
                       * (0.60 * u_ambient_sky_rgb + 1.15 * max(u_sun_dir.y, 0.0) * u_sun_rgb);
            frag_color = vec4(tonemap(atmosphere_segment(plain, u_camera_pos, dir, dist)), 1.0);
            return;
        }
        // Reflectancia y nube reflejada como el mar (kSeaReflectance = 0.55,
        // kSeaCloudRefl = 0.12 en water_shaders.h): el horizonte casa.
        float fresnel = 0.04 + 0.96 * pow(clamp(1.0 + dir.y, 0.0, 1.0), 5.0);
        const vec3 deep = vec3(0.015, 0.19, 0.34);
        vec3 body = deep * (0.45 + 0.55 * max(u_sun_dir.y, 0.0));
        vec3 refl = vec3(dir.x, -dir.y, dir.z);
        vec4 cloud = cloud_layer(refl);
        vec3 sky_refl = mix(sky_color(refl), cloud.rgb, cloud.a * 0.12);
        vec3 lit = mix(body, sky_refl, fresnel * 0.55);
        radiance = atmosphere_segment(lit, u_camera_pos, dir, dist);
    }

    frag_color = vec4(tonemap(radiance), 1.0);
}
)glsl";

#undef PT_GLSL_SKY_COMMON
#undef PT_GLSL_CLOUDS

} // namespace render
