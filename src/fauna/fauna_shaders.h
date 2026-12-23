#pragma once

#include "render/atmosphere_glsl.h"
#include "render/clouds_glsl.h"
#include "render/shadow_shaders.h"
#include "render/terrain_shader_constants.h"

// Incluir antes que render/terrain_shaders.h (que retira las macros GLSL
// comunes) o en una unidad de compilación que no lo use.

namespace fauna {

// Malla en metros: +X avance, +Y arriba, ±Z alas (el exportador glTF pasa el
// Z arriba de Blender a Y arriba). El ala es una bisagra doble: el brazo gira
// en el hombro y la mano en el codo, con la mano retrasada en el ciclo, así
// que el desplazamiento crece con la distancia al cuerpo.
constexpr const char* kFaunaVert = R"glsl(
#version 460 core
layout (location = 0) in vec3 a_pos;
layout (location = 1) in vec3 a_color;
layout (location = 2) in vec3 a_normal;
layout (location = 3) in vec4 i_pos_scale;    // xyz posición, w escala
layout (location = 4) in vec4 i_forward_bank; // xyz rumbo unitario, w alabeo (rad)
layout (location = 5) in vec4 i_wing;         // x fase (rad), y potencia [0,1], z tono

uniform mat4 u_view;
uniform mat4 u_proj;
uniform vec2 u_joints; // |z| del hombro y del codo (m)
uniform vec3 u_beat;   // semiamplitud del aleteo, diedro del brazo y de la mano (rad)

out vec3 v_world_pos;
flat out vec3 v_color;
flat out vec3 v_normal;
flat out float v_wing;

const float kHandLag = 0.95;   // rad de ciclo que la mano va detrás del brazo
const float kHandGain = 1.25;  // la mano barre más ángulo que el brazo
const float kBodyBob = 0.30;   // el cuerpo sube cuando el ala empuja hacia abajo

void main() {
    float beat = u_beat.x * i_wing.y;
    float arm = mix(u_beat.y, 0.12, i_wing.y) + beat * sin(i_wing.x);
    float hand = mix(u_beat.z, 0.0, i_wing.y) + kHandGain * beat * sin(i_wing.x - kHandLag);

    vec3 p = a_pos;
    vec3 n = a_normal;
    float side = a_pos.z < 0.0 ? -1.0 : 1.0;
    float reach = abs(a_pos.z) - u_joints.x;
    v_wing = step(1e-4, reach);
    if (reach > 0.0) {
        float arm_len = u_joints.y - u_joints.x;
        float d_arm = min(reach, arm_len);
        float d_hand = max(reach - arm_len, 0.0);
        p.z = side * (u_joints.x + d_arm * cos(arm) + d_hand * cos(hand));
        p.y = a_pos.y + d_arm * sin(arm) + d_hand * sin(hand);
        float tilt = side * (d_hand > 0.0 ? hand : arm);
        n = vec3(n.x, n.y * cos(tilt) + n.z * sin(tilt), n.z * cos(tilt) - n.y * sin(tilt));
    }
    p.y -= kBodyBob * beat * (u_joints.y - u_joints.x) * sin(i_wing.x);

    vec3 f = i_forward_bank.xyz;
    vec3 right0 = normalize(cross(f, vec3(0.0, 1.0, 0.0)));
    vec3 up0 = cross(right0, f);
    float cb = cos(i_forward_bank.w);
    float sb = sin(i_forward_bank.w);
    vec3 right = cb * right0 - sb * up0;
    vec3 up = cb * up0 + sb * right0;

    v_world_pos = i_pos_scale.xyz + i_pos_scale.w * (f * p.x + up * p.y + right * p.z);
    v_normal = normalize(f * n.x + up * n.y + right * n.z);
    v_color = a_color * i_wing.z;
    gl_Position = u_proj * u_view * vec4(v_world_pos, 1.0);
}
)glsl";

// Luz de exterior de kVegFrag (sol + ambiente hemisférico, sombra en cascada,
// nubes y perspectiva aérea). La normal llega por cara desde el vértice: en
// un ave de pocos píxeles las derivadas de pantalla no son fiables. Coste: 4
// lecturas PCF de una cascada; sin texturas de color.
constexpr const char* kFaunaFrag = R"glsl(
#version 460 core
in vec3 v_world_pos;
flat in vec3 v_color;
flat in vec3 v_normal;
flat in float v_wing;

uniform vec3 u_camera_pos;

out vec4 frag_color;
)glsl" PT_GLSL_SKY_COMMON PT_GLSL_CLOUDS R"glsl(
)glsl" PT_GLSL_SHADOW_COMMON R"glsl(
// La pluma extendida y el ala de mariposa dejan pasar parte del sol.
const float kWingTransmission = 0.45;

void main() {
    vec3 normal = normalize(v_normal);
    float n_dot_l = dot(normal, u_sun_dir);
    float diffuse = max(n_dot_l, 0.0) + kWingTransmission * v_wing * max(-n_dot_l, 0.0);
    vec3 hemi = mix(u_ambient_ground_rgb, u_ambient_sky_rgb, normal.y * 0.5 + 0.5);
    float sun_vis = csm_visibility(v_world_pos, vec3(0.0, 1.0, 0.0)) * cloud_shadow(v_world_pos);
    vec3 lit = v_color * (0.60 * hemi + 1.15 * diffuse * u_sun_rgb * sun_vis);
    frag_color = vec4(tonemap(apply_atmosphere(lit, u_camera_pos, v_world_pos)), 1.0);
}
)glsl";

} // namespace fauna
