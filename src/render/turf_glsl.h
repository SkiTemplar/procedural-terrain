#pragma once

// Pradera: la hierba no es un verde plano. Lleva un mosaico de manchas con más
// o menos vigor (humedad, especies, pasto rozado) y, de cerca, macollas con su
// lado al sol y su hueco en sombra. No decide dónde crece la hierba, que lo
// dicta la paleta: solo varía la que ya hay. Requiere rock_noise().
#define PT_GLSL_TURF R"glsl(
uniform float u_turf; // 1 en los mundos de pradera
const int kTurfPatches = 3;
const float kTurfPatchM[kTurfPatches] = float[](130.0, 37.0, 10.5);
const float kTurfPatchWeight[kTurfPatches] = float[](0.34, 0.38, 0.28);
const vec3 kTurfLush = vec3(0.74, 0.86, 0.80);   // hierba densa y húmeda
const vec3 kTurfWorn = vec3(1.24, 1.06, 1.02);   // rala, con tallo seco a la vista
const float kTurfGrey = 0.16;      // la hoja al sol refleja cielo: verde menos puro
const int kTussockSizes = 2;
const float kTussockM[kTussockSizes] = float[](2.3, 0.62);
const float kTussockTilt = 0.20;
const float kTussockTone = 0.34;

// Fracción de hierba de un color: verde dominante.
float turf_amount(vec3 albedo) {
    return smoothstep(0.02, 0.08, albedo.g - max(albedo.r, albedo.b));
}
// Devuelve el albedo y gira `normal`. `footprint` = metros por píxel.
vec3 turf(vec3 albedo, vec3 pos, float footprint, float amount, inout vec3 normal) {
    float vigor = 0.5;
    for (int i = 0; i < kTurfPatches; ++i) {
        float fade = 1.0 - smoothstep(0.12, 0.40, footprint / kTurfPatchM[i]);
        if (fade <= 0.0) break;
        vigor += fade * kTurfPatchWeight[i]
               * (rock_noise(vec3(pos.x, 0.0, pos.z) / kTurfPatchM[i] + float(i) * 23.1).x - 0.5);
    }
    vec3 tone = mix(kTurfWorn, kTurfLush, smoothstep(0.30, 0.70, vigor));
    vec2 tilt = vec2(0.0);
    for (int i = 0; i < kTussockSizes; ++i) {
        float fade = 1.0 - smoothstep(0.10, 0.35, footprint / kTussockM[i]);
        if (fade <= 0.0) break;
        vec4 n = rock_noise(vec3(pos.x, 0.0, pos.z) / kTussockM[i] + float(i) * 7.9);
        tilt -= fade * kTussockTilt * n.yw;
        tone *= 1.0 + fade * kTussockTone * (n.x - 0.5);
    }
    normal = normalize(normal + amount * vec3(tilt.x, 0.0, tilt.y));
    float luma = dot(albedo, vec3(0.2126, 0.7152, 0.0722));
    return mix(albedo, mix(albedo, vec3(luma), kTurfGrey) * tone, amount);
}
)glsl"
