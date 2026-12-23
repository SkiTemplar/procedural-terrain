#pragma once

// Trozo GLSL: curva tonal ACES y gradación final. La usan los materiales
// cuando pintan directamente sobre el destino y el último pase del acabado
// (render/post_shaders.h) cuando la escena se dibuja en HDR.
#define PT_GLSL_TONEMAP R"glsl(
// Tonemapping ACES (Narkowicz): rolloff fílmico del rango alto → contraste y
// color sin quemar.
vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}

// Gradación final de estilo juego: algo más de saturación y una curva S
// suave sobre la salida de ACES (que desatura los medios tonos), más un tinte
// para las sombras y otro para las luces (render/color_grade.h). Por defecto,
// la gradación común a todos los mundos.
uniform float u_grade_saturation = 1.10;
uniform float u_grade_contrast = 0.22;
uniform vec3 u_grade_shadow_tint = vec3(1.0);
uniform vec3 u_grade_highlight_tint = vec3(1.0);

vec3 grade(vec3 c) {
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    // El tinte de las luces se apaga hacia el blanco: nieve, nubes y horizonte
    // conservan su color.
    vec3 light_tint = mix(u_grade_highlight_tint, vec3(1.0), smoothstep(0.55, 0.85, luma));
    c *= mix(u_grade_shadow_tint, light_tint, smoothstep(0.05, 0.45, luma));
    c = max(mix(vec3(luma), c, u_grade_saturation), vec3(0.0));
    c = clamp(c, 0.0, 1.0);
    return mix(c, c * c * (3.0 - 2.0 * c), u_grade_contrast);
}
)glsl"
