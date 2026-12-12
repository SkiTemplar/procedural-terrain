#pragma once

// Trozo GLSL compartido: atmósfera física (dispersión simple Rayleigh + Mie +
// bruma de valle) y tonemap común. Se inserta por concatenación de literales
// tras las declaraciones de cada fragment shader (terreno/vegetación, hierba,
// agua y cielo); usa u_camera_pos, que todos declaran antes de insertarlo.
//
// Todo se calcula en radiancia HDR lineal: cada material aplica primero
// apply_atmosphere() y luego tonemap(), y el cielo sale de la MISMA función
// de dispersión con el rayo llevado al infinito. Así, a distancia grande,
// cualquier superficie converge exactamente al color del cielo de su
// dirección y el horizonte no tiene costura.
//
// Modelo (Nishita 1993; Hoffman y Preetham 2002; Bruneton y Neyret 2008):
// - Tres capas con densidad exponencial en altura: Rayleigh (β por canal,
//   H = 8 km), aerosol Mie (β = 21e-6 /m, albedo 0.9, H = 1.2 km) y bruma de
//   valle de gotas (u_fog_density, albedo 1, H = 400 m).
// - Tierra plana: la columna de densidad de un segmento tiene integral
//   analítica; la de un rayo al infinito es H·exp(-y/H)/μ.
// - Dispersión simple con la proporción entre capas constante a lo largo del
//   rayo: L_in = E_sol·T_sol·(Σ β_i·col_i·P_i / τ)·(1 − e^-τ). Es exacta en un
//   medio de composición uniforme; la transmitancia hacia el sol se evalúa a
//   la altura de la cámara (el sol está fijo a 30°: varía <10 % en la isla).
// - Las órdenes de dispersión múltiple se aproximan con una fase isótropa
//   añadida (kMultiScatter / 4π): aclara el horizonte y la sombra del cielo.
#define PT_GLSL_SKY_COMMON R"glsl(
uniform vec3 u_sun_dir;       // hacia el sol, normalizado
uniform float u_fog_density;  // bruma de valle: extinción a nivel del mar (1/m)
// 1 = mundo sin atmósfera (WorldRecipe::has_atmosphere): ni extinción ni
// dispersión, así que el cielo es negro y el terreno no se vela a distancia.
uniform float u_airless = 0.0;
// Cielo de la receta del mundo (WorldRecipe::sky). Los valores por defecto
// son los de la Tierra: Rayleigh del aire, aerosol con albedo 0.9 y fase de
// asimetría 0.76.
uniform float u_rayleigh_scale = 1.0;
uniform vec3 u_mie_scat = vec3(21e-6);
uniform vec3 u_mie_ext = vec3(21e-6 / 0.9);
uniform float u_mie_scale_height = 1200.0;
uniform float u_mie_g = 0.76;
uniform float u_sun_angular_radius = 0.00465;
uniform float u_water_clouds = 1.0;
// Luz de exterior del terreno y llanura bajo el horizonte (SkyParams).
uniform vec3 u_ambient_sky_rgb = vec3(0.56, 0.68, 0.90);
uniform vec3 u_ambient_ground_rgb = vec3(0.30, 0.31, 0.26);
uniform vec3 u_sun_rgb = vec3(1.0, 0.94, 0.82);
uniform vec3 u_horizon_ground = vec3(0.0);
// Recorte de costa: fuera del dominio hay mar donde dot(xz, u_open_sea.xy) >
// u_open_sea.z y tierra en el resto. xy = 0: sin distinción.
uniform vec3 u_open_sea = vec3(0.0);

bool beyond_is_land(vec2 xz) {
    return dot(u_open_sea.xy, u_open_sea.xy) > 0.0 && dot(xz, u_open_sea.xy) < u_open_sea.z;
}

const vec3 kBetaRayleigh = vec3(5.8e-6, 13.5e-6, 33.1e-6); // 680/550/440 nm

// Inversa de la altura de escala de cada capa: x = Rayleigh, y = Mie, z = bruma.
vec3 inv_scale_height() {
    return vec3(1.0 / 8000.0, 1.0 / u_mie_scale_height, 1.0 / 400.0);
}
// Irradiancia solar fuera de la atmósfera en las unidades de radiancia del
// sombreado de materiales (calibrada para que el cenit y la bruma lejana
// casen con la exposición del terreno a mediodía).
const float kSunIrradiance = 30.0;
const float kMultiScatter = 0.4;
const float kExposure = 1.0;
// Longitud con la que se estima la proporción entre capas de un rayo largo:
// en rayos de cientos de km solo los primeros ~20 km (≈ 1/β) aportan luz; con
// la columna completa, mirar justo bajo o sobre el horizonte daría
// proporciones distintas y una línea en el horizonte. Coincide con el far plane.
const float kRatioLength = 20000.0;

// Columnas de densidad relativa (m) de las tres capas sobre un segmento que
// parte a altura y0 y sube dy en una longitud dist. Integral analítica de
// exp(-y/H); con |dy/H| pequeño la diferencia cancela y se usa el punto medio.
vec3 density_columns(float y0, float dy, float dist) {
    vec3 inv_h = inv_scale_height();
    vec3 k = dy * inv_h;
    vec3 e0 = exp(-y0 * inv_h);
    vec3 e1 = exp(-(y0 + dy) * inv_h);
    vec3 mid = exp(-(y0 + 0.5 * dy) * inv_h);
    bvec3 flat_ray = lessThan(abs(k), vec3(1e-3));
    vec3 k_safe = mix(k, vec3(1.0), flat_ray); // sin 0/0 en la rama descartada
    return dist * mix((e0 - e1) / k_safe, mid, flat_ray);
}

// Espesor óptico por canal de unas columnas (R, M, bruma).
vec3 optical_depth(vec3 col) {
    return (1.0 - u_airless)
         * (u_rayleigh_scale * kBetaRayleigh * col.x + u_mie_ext * col.y
            + vec3(u_fog_density * col.z));
}

// Transmitancia de la luz del sol hasta la altura y (rayo al infinito).
vec3 sun_transmittance(float y) {
    vec3 inv_h = inv_scale_height();
    vec3 col = exp(-y * inv_h) / inv_h;
    return exp(-optical_depth(col) / max(u_sun_dir.y, 0.05));
}

float phase_rayleigh(float mu) {
    return 0.0596831 * (1.0 + mu * mu); // 3/(16π)
}

// Cornette-Shanks: Henyey-Greenstein con el factor (1 + μ²) de Rayleigh.
float phase_mie(float mu) {
    float g2 = u_mie_g * u_mie_g;
    float denom = 1.0 + g2 - 2.0 * u_mie_g * mu;
    return 0.1193662 * (1.0 - g2) * (1.0 + mu * mu)
         / ((2.0 + g2) * denom * sqrt(denom)); // 3/(8π)
}

// Radiancia dispersada hacia la cámara por un rayo de opacidad (1 − T),
// con la proporción entre capas de col_ratio y coseno mu respecto del sol.
vec3 inscattered(vec3 col_ratio, vec3 opacity, float mu, float y_cam) {
    float iso = kMultiScatter * 0.0795775; // 1/(4π)
    vec3 scat_mie = u_mie_scat * col_ratio.y + vec3(u_fog_density * col_ratio.z);
    vec3 scat = (1.0 - u_airless)
              * (u_rayleigh_scale * kBetaRayleigh * col_ratio.x * (phase_rayleigh(mu) + iso)
                 + scat_mie * (phase_mie(mu) + iso));
    vec3 albedo = scat / max(optical_depth(col_ratio), vec3(1e-12));
    return kSunIrradiance * sun_transmittance(y_cam) * albedo * opacity;
}

// Perspectiva aérea de un tramo de longitud dist desde cam en la dirección
// unitaria dir: atenúa la radiancia del fondo y suma la dispersión del aire.
vec3 atmosphere_segment(vec3 radiance, vec3 cam, vec3 dir, float dist) {
    vec3 col = density_columns(cam.y, dir.y * dist, dist);
    vec3 col_ratio = dist > kRatioLength
        ? density_columns(cam.y, dir.y * kRatioLength, kRatioLength) : col;
    vec3 trans = exp(-optical_depth(col));
    return radiance * trans
         + inscattered(col_ratio, 1.0 - trans, dot(dir, u_sun_dir), cam.y);
}

// Estilización de la perspectiva aérea de las SUPERFICIES (dirección de arte
// low-poly): a media distancia y mirando hacia abajo el espesor óptico se
// reduce (kAerialNear, kAerialDown) para que la isla vista desde el aire
// conserve contraste y saturación; a partir de kAerialFullM vuelve al modelo
// completo, de modo que en el horizonte el terreno sigue convergiendo al
// color del cielo de su dirección sin costura.
const float kAerialNear = 0.5;
const float kAerialDown = 0.65;
const float kAerialFullStartM = 5000.0;
const float kAerialFullM = 18000.0;

vec3 apply_atmosphere(vec3 radiance, vec3 cam, vec3 pos) {
    vec3 d = pos - cam;
    float dist = length(d);
    vec3 dir = d / max(dist, 1e-4);
    float k = mix(kAerialNear, 1.0, smoothstep(kAerialFullStartM, kAerialFullM, dist))
            * mix(1.0, kAerialDown, smoothstep(0.05, 0.45, -dir.y));
    vec3 col = density_columns(cam.y, dir.y * dist, dist);
    vec3 col_ratio = dist > kRatioLength
        ? density_columns(cam.y, dir.y * kRatioLength, kRatioLength) : col;
    vec3 trans = exp(-optical_depth(col) * k);
    return radiance * trans
         + inscattered(col_ratio, 1.0 - trans, dot(dir, u_sun_dir), cam.y);
}

// Radiancia del cielo (HDR, sin tonemap) vista desde la cámara: el mismo
// modelo con el rayo al infinito. Horizonte pálido (τ → ∞, solo queda el
// albedo de dispersión), cenit azul (τ pequeño, domina Rayleigh) y aureola
// de Mie hacia el sol. Bajo el horizonte se usa la dirección rasante.
vec3 sky_color(vec3 dir) {
    float y = u_camera_pos.y;
    float mu_up = max(dir.y, 1e-3);
    vec3 inv_h = inv_scale_height();
    vec3 col = exp(-y * inv_h) / (inv_h * mu_up);
    vec3 col_ratio = density_columns(y, mu_up * kRatioLength, kRatioLength);
    vec3 opacity = 1.0 - exp(-optical_depth(col));
    return inscattered(col_ratio, opacity, dot(dir, u_sun_dir), y);
}

// Peso escalar de la bruma (1 − transmitancia media) para quien necesite una
// fracción y no una radiancia.
float fog_amount(vec3 cam_pos, vec3 frag_pos) {
    vec3 d = frag_pos - cam_pos;
    vec3 col = density_columns(cam_pos.y, d.y, length(d));
    return 1.0 - dot(exp(-optical_depth(col)), vec3(1.0 / 3.0));
}

// Tonemapping ACES (Narkowicz): rolloff fílmico del rango alto → contraste y
// color sin quemar.
vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}

// Exposición + ACES comunes a todos los pases: la radiancia de cualquier
// material y la del cielo pasan por la misma curva.
// Gradación final de estilo juego: algo más de saturación y una curva S
// suave sobre la salida de ACES (que desatura los medios tonos).
const float kGradeSaturation = 1.10;
const float kGradeContrast = 0.22;

vec3 grade(vec3 c) {
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = max(mix(vec3(luma), c, kGradeSaturation), vec3(0.0));
    c = clamp(c, 0.0, 1.0);
    return mix(c, c * c * (3.0 - 2.0 * c), kGradeContrast);
}

// Sin atmósfera la cámara expone para el regolito soleado: no hay cielo que
// sume luz y, con el sol bajo, el llano recibe solo sin(altura) del sol
// (exposición de las fotos del Apolo, no la de un paisaje terrestre).
const float kAirlessExposure = 2.2;

vec3 tonemap(vec3 radiance) {
    return grade(aces(radiance * kExposure * mix(1.0, kAirlessExposure, u_airless)));
}
)glsl"
