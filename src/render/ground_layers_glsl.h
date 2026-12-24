#pragma once

#include "render/terrain_shader_constants.h"

// Capas del suelo resueltas por píxel. La malla trae en cada nodo el color de
// lo que hay debajo y tres coberturas continuas (terrain::Palette::Layers):
// nieve, arena del erg y parte de roca estratificada. El contacto se decide
// aquí: con el color compuesto en el nodo seguía los triángulos en dientes de
// sierra.

// Color de la serie en un punto de mundo; lo usan el vértice (lo que la malla
// ya lleva pintado) y el fragment (la capa que aflora en el píxel).
#define PT_GLSL_STRATA_LOOKUP R"glsl(
layout(binding = )glsl" PT_GLSL_STR(PT_STRATA_COLOR_UNIT) R"glsl() uniform sampler2D u_strata_color;
layout(binding = )glsl" PT_GLSL_STR(PT_STRATA_TOP_UNIT) R"glsl() uniform sampler2D u_strata_top;
uniform int u_layers_enabled; // 0 en el zócalo: su atributo no lleva capas
uniform int u_has_strata;
uniform float u_strata_depth; // m que cubre u_strata_color

// Profundidad bajo el techo, en fracción de la tabla.
float strata_coord(vec3 p, float half_size) {
    float n = float(textureSize(u_strata_top, 0).x);
    vec2 uv = ((p.xz / (2.0 * half_size) + 0.5) * (n - 1.0) + 0.5) / n;
    return (textureLod(u_strata_top, uv, 0.0).r - p.y) / u_strata_depth;
}
)glsl"

// Requiere value_noise(), u_sun_dir y u_terrain_half.
#define PT_GLSL_GROUND_LAYERS PT_GLSL_STRATA_LOOKUP R"glsl(
in vec3 v_layers; // nieve, arena, parte estratificada
in vec3 v_strata; // color de la serie que el nodo lleva en su color base
uniform int u_has_snow;
uniform float u_snow_line;
uniform float u_snow_span;
uniform int u_has_world_sand;
uniform vec3 u_world_sand;

// Una octava de ruido que se apaga cuando su periodo baja de un par de píxeles.
float edge_octave(vec2 p, float freq, float footprint) {
    float w = 1.0 - smoothstep(0.20, 0.50, footprint * freq);
    return w > 0.0 ? w * (value_noise(p * freq + freq * 97.0) - 0.5) : 0.0;
}

// Cobertura continua -> contacto: lenguas de ~18 m con borde menudo.
// La cota entra en el dominio del ruido: solo con la planta, en una pared se
// estiraba en rayas verticales.
float layer_edge(float cover, vec3 pos, float footprint) {
    vec2 p = pos.xz + pos.y * vec2(0.8, 0.6);
    float width = 0.04 + 0.7 * fwidth(cover) + min(0.04 * footprint, 0.20);
    if (cover <= 0.05) return 0.0;
    if (cover >= 0.95) return 1.0;
    float k = cover + 0.45 * edge_octave(p, 0.055, footprint)
                    + 0.14 * edge_octave(p, 0.27, footprint)
                    + 0.06 * edge_octave(p, 1.30, footprint);
    return smoothstep(0.5 - width, 0.5 + width, k);
}

// Mismo color que Palette::snow y snow_aspect_tint (palette.cpp).
vec3 snow_albedo(vec3 p, vec3 normal) {
    vec3 c = mix(vec3(0.80, 0.82, 0.85), vec3(0.90, 0.90, 0.88),
                 clamp((p.y - u_snow_line) / u_snow_span, 0.0, 1.0));
    float sunny = clamp(dot(normal, u_sun_dir) / max(u_sun_dir.y, 0.1) - 1.0, -1.0, 1.0);
    return c * mix(vec3(0.88, 0.93, 1.01), vec3(1.04, 1.01, 0.95), smoothstep(-0.6, 0.6, sunny));
}

// Barniz del desierto: chorreras oscuras de manganeso y hierro que bajan por el
// cantil masivo desde su borde. Anchas (~9 m) y finas (~2.5 m), cortadas en
// tramos de decenas de metros. Solo dependen de la planta y poco de la cota,
// así que en una pared se leen verticales.
float desert_varnish(vec3 p, float footprint) {
    float wide = value_noise(p.xz * 0.11 + p.y * 0.004);
    float fine = mix(0.5, value_noise(p.xz * 0.40 - p.y * 0.007), 1.0 - smoothstep(0.6, 1.6, footprint));
    float reach = value_noise(vec2(p.x + p.z, p.y) * vec2(0.021, 0.027));
    return smoothstep(0.46, 1.00, 0.62 * wide + 0.38 * fine + 0.45 * (reach - 0.5));
}

// Un contacto entre capas no es un plano perfecto: la erosión y el derrubio lo
// hacen subir y bajar unos decímetros. De lejos no se distingue y se apaga.
vec3 weathered_contact(vec3 p, float footprint) {
    vec2 q = p.xz + p.y * vec2(0.8, 0.6);
    p.y += 1.5 * edge_octave(q, 0.21, footprint) + 0.5 * edge_octave(q, 0.90, footprint);
    return p;
}

// `sand`: arena del erg en el píxel (1 en los mundos sin arena propia).
vec3 ground_layers(vec3 albedo, vec3 p, vec3 normal, float footprint, out float sand) {
    sand = 1.0;
    if (u_has_strata != 0) {
        vec4 here = texture(u_strata_color, vec2(strata_coord(weathered_contact(p, footprint), u_terrain_half), 0.5));
        float exposed = clamp(v_layers.z, 0.0, 1.0);
        albedo *= mix(vec3(1.0), clamp(here.rgb / max(v_strata, vec3(0.03)), 0.4, 2.5), exposed);
        float cliff = here.a * exposed * (1.0 - smoothstep(0.45, 0.70, normal.y));
        if (cliff > 0.01) {
            albedo *= mix(vec3(1.0), vec3(0.62, 0.55, 0.54), cliff * desert_varnish(p, footprint));
        }
    }
    float patches = 0.95 + 0.10 * value_noise(p.xz * 0.034);
    if (u_has_world_sand != 0) {
        sand = layer_edge(v_layers.y, p, footprint);
        albedo = mix(albedo, u_world_sand * patches, sand);
    }
    if (u_has_snow != 0) {
        albedo = mix(albedo, snow_albedo(p, normal) * patches,
                     layer_edge(v_layers.x, p, footprint));
    }
    return albedo;
}
)glsl"
