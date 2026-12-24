#pragma once

// Trozo GLSL del MAR (T3): oleaje multiescala, tren de costa que se refracta y
// rompe por calado, espuma de rompiente, lavado (swash) y reflejo de la isla.
// Se inserta en kWaterFrag (render/water_shaders.h) tras WaterSurf,
// kMicroAlpha, w_corner_hash y w_vnoise, y antes de inland_surface (el remanso del
// estuario hereda sea_waves).
//
// JERARQUÍA DE ESCALAS. La superficie es una suma de trenes sinusoidales
// direccionales con dispersión de aguas profundas (ω² = g·k), λ de 118 m a
// 1.4 m en progresión geométrica: mar de fondo (los tres largos, casi
// alineados con el viento), mar de viento (abanico más abierto) y rizado. La
// pendiente a·k de cada tren es casi constante, como en el rango de
// saturación del espectro (Phillips). Cada tren que el píxel ya no resuelve
// (λ < ~4 huellas) se retira de la normal y su varianza de pendiente ½(a·k)²
// pasa a la rugosidad α² del GGX (filtrado tipo LEAN): de lejos el mar no
// centellea y el camino de destellos del sol se ensancha solo.
//
// TREN DE COSTA. La textura del fondo trae τ, el tiempo de viaje de la ola
// hasta la orilla por la eikonal |∇τ| = 1/c(h) (terrain/shore_waves). La fase
// (t + τ)/T pone las crestas en las isócronas: paralelas a la orilla, más
// juntas al bajar el calado, y avanzando hacia ella. Un término de fase a lo
// largo del viento (mitad del de Snell) las inclina en la costa oblicua para
// que no lleguen a la vez a toda la playa. La altura crece por asomeramiento
// (ley de Green, H ∝ h^-¼), varía de cresta en cresta (grupos de olas) y la
// ola rompe donde H ≥ γ·h (McCowan): a partir de ahí es un bore de espuma que
// llega a la orilla y sube por la playa como lámina de lavado.
#define PT_GLSL_SEA R"glsl(
uniform float u_land_top;  // m: cota máxima del terreno (corta la marcha del reflejo)
uniform float u_snow_line; // m: nieve estacional de referencia
uniform float u_tree_line; // m sobre el mar: isoterma del bosque
uniform float u_wave_period; // s: periodo del mar de fondo (terrain::kShoreWavePeriodS)
uniform float u_travel_cap;  // s: tope de τ (terrain::kShoreTravelCapS)

const int kSeaWaves = 12;
const int kSwellWaves = 3;
const float kSeaLambda[kSeaWaves] = float[](118.0, 79.0, 53.0, 35.0, 23.5, 15.7,
                                            10.5, 7.0, 4.7, 3.1, 2.1, 1.4);
// Desvío de cada tren respecto al viento (rad), alternado para no sumar en fase.
const float kSeaAngle[kSeaWaves] = float[](0.0, 0.30, -0.22, 0.62, -0.55, 0.20,
                                           -0.80, 0.92, -0.38, 0.70, -1.00, 0.33);
// Pendiente a·k de cada tren (mar de fondo tendido, mar de viento más picado).
const float kSeaSteep[kSeaWaves] = float[](0.022, 0.024, 0.028, 0.040, 0.046, 0.050,
                                           0.052, 0.052, 0.048, 0.046, 0.042, 0.038);
const float kSeaPhase[kSeaWaves] = float[](0.0, 2.1, 4.4, 1.3, 5.6, 3.2,
                                           0.7, 4.9, 2.6, 6.0, 1.8, 3.9);
// Reflectancia del mar respecto al Fresnel físico cerca de la cámara: menos
// espejo, más cuerpo de agua. Hacia el horizonte sube a kSeaGrazingRefl y el
// mar lejano se funde con el cielo brumoso de su dirección.
const float kSeaReflectance = 0.60;
const float kSeaGrazingRefl = 0.90;
// Fase a lo largo del viento del tren de costa, en fracción de la de Snell.
const float kShoreObliquity = 0.5;
// Calado de referencia de la ley de Green y tope del asomeramiento.
const float kShoalRefDepthM = 6.0;
const float kShoalMax = 1.5;

// Rachas (cat's paws): el mar de viento va más rizado en manchas de ~150 y
// ~50 m que derivan con el viento. Solo modula la amplitud de los trenes.
float wind_gusts(vec2 p, vec2 wd) {
    vec2 q = p - wd * (u_time * 2.5);
    return 0.55 + 0.60 * w_vnoise(q * 0.0065) + 0.35 * (w_vnoise(q * 0.021 + 7.7) - 0.5);
}

// Huella del píxel medida A LO LARGO de la dirección d (filtrado anisótropo):
// a incidencia rasante el píxel se alarga en profundidad, pero un tren que
// viaja de lado sigue resuelto en horizontal. Con la huella mayor para todos
// los trenes, el rizado desaparecía a 100 m y el mar quedaba en manchas de
// aceite. g_pixel_xz = (dFdx, dFdy) de la posición en xz, lo fija main().
vec4 g_pixel_xz;
float footprint_along(vec2 d) {
    return max(abs(dot(g_pixel_xz.xy, d)), abs(dot(g_pixel_xz.zw, d))) + 1e-3;
}

// GRUPOS DE OLAS. Un tren sinusoidal puro es coherente en todo el mar, y dos
// trenes cruzados de λ parecida dibujan una malla regular: el destello del sol
// la enseñaba como la trama de un tejido. Un mar real tiene espectro continuo
// en frecuencia y dirección, así que sus crestas solo conservan la fase unas
// pocas longitudes de onda. Cada tren del mar de viento lleva por eso su
// propio ruido, que mueve su fase y su amplitud, con celdas proporcionales a su
// λ en los ejes de su dirección (ninguna retícula común) y avanzando a la
// velocidad de grupo, la mitad de la de fase en aguas profundas.
const float kPacketAlong = 2.2;  // celda en la dirección de avance (λ)
const float kPacketAcross = 1.6; // celda a lo largo de la cresta (λ)
const float kPacketPhase = 5.5;  // rad: recorrido del ruido de fase

// Ruido de valor con derivadas; q en celdas. Devuelve (n en 0..1, ∂n/∂q).
vec3 wave_packet(vec2 q) {
    vec2 i = floor(q);
    vec2 f = q - i;
    vec2 u = f * f * (3.0 - 2.0 * f);
    vec2 du = 6.0 * f * (1.0 - f);
    vec4 h = w_corner_hash(i) * (1.0 / 288.0);
    vec2 row = mix(h.xz, h.yw, u.x);
    return vec3(mix(row.x, row.y, u.y),
                du.x * mix(h.y - h.x, h.w - h.z, u.y), du.y * (row.y - row.x));
}

// Tren i del mar de viento: suma su pendiente resuelta y su varianza a acc.
// p en los ejes del viento; ak = pendiente a·k sin modular.
void wind_train(int i, vec2 p, float spread, float ak, inout vec3 acc, vec4 fw) {
    float ang = kSeaAngle[i] * spread;
    vec2 d = vec2(cos(ang), sin(ang));
    float lambda = kSeaLambda[i];
    float k = 6.2831853 / lambda;
    float omega = sqrt(9.81 * k);
    vec2 cell = 1.0 / (lambda * vec2(kPacketAlong, kPacketAcross));
    vec2 r = vec2(dot(p, d), d.x * p.y - d.y * p.x);
    vec2 q = vec2(r.x - 0.5 * omega / k * u_time, r.y) * cell;
    vec3 pk = wave_packet(q + kSeaPhase[i] * vec2(7.3, 3.1));
    float ph = k * r.x - omega * u_time + kSeaPhase[i] + kPacketPhase * pk.x;
    // Vector de onda local: k·d + ∇fase, en unidades de k.
    vec2 dk = kPacketPhase / k * pk.yz * cell;
    vec2 dir = d * (1.0 + dk.x) + vec2(-d.y, d.x) * dk.y;
    // El filtro mide la huella con la longitud de onda LOCAL: donde el ruido
    // de fase comprime las crestas, el tren se retira antes.
    float fp = max(abs(dot(fw.xy, dir)), abs(dot(fw.zw, dir))) + 1e-3;
    float resolved = 1.0 - smoothstep(0.12, 0.30, fp / lambda);
    ak *= kSeaSteep[i];
    acc.z += 0.5 * ak * ak * (1.0 - resolved * resolved);
    acc.xy += (ak * (0.35 + 1.30 * pk.x) * resolved * cos(ph)) * dir;
}

// Pendiente (x, z) resuelta y varianza de pendiente no resuelta del oleaje
// direccional. swell_k escala el mar de fondo (0 donde lo sustituye el tren
// de costa) y sea_k el mar de viento (costa abrigada: menos).
vec3 sea_directional(vec2 p, vec2 wd, float swell_k, float sea_k) {
    vec2 perp = vec2(-wd.y, wd.x);
    float spread = 1.0 - 0.45 * u_wind_focus;
    float ak = sea_k * wind_gusts(p, wd);
    vec3 acc = vec3(0.0); // pendiente en los ejes del viento, varianza
    vec2 pw = vec2(dot(p, wd), dot(p, perp));
    vec4 fw = vec4(dot(g_pixel_xz.xy, wd), dot(g_pixel_xz.xy, perp),
                   dot(g_pixel_xz.zw, wd), dot(g_pixel_xz.zw, perp));
    for (int i = 0; i < kSwellWaves; ++i) {
        float ang = kSeaAngle[i] * spread * 0.5;
        vec2 d = vec2(cos(ang), sin(ang));
        float k = 6.2831853 / kSeaLambda[i];
        float a = kSeaSteep[i] * swell_k;
        float fp = max(abs(dot(fw.xy, d)), abs(dot(fw.zw, d))) + 1e-3;
        float resolved = 1.0 - smoothstep(0.12, 0.30, fp / kSeaLambda[i]);
        acc.z += 0.5 * a * a * (1.0 - resolved * resolved);
        acc.xy += (a * resolved * cos(k * dot(pw, d) - sqrt(9.81 * k) * u_time + kSeaPhase[i])) * d;
    }
    // Llamadas explícitas en vez de un bucle: con el índice literal el
    // controlador pliega las tablas en compilación; el bucle costaba 1.3-2.3 ms
    // más a 1920×1080.
    wind_train(3, pw, spread, ak, acc, fw);
    wind_train(4, pw, spread, ak, acc, fw);
    wind_train(5, pw, spread, ak, acc, fw);
    wind_train(6, pw, spread, ak, acc, fw);
    wind_train(7, pw, spread, ak, acc, fw);
    wind_train(8, pw, spread, ak, acc, fw);
    wind_train(9, pw, spread, ak, acc, fw);
    wind_train(10, pw, spread, ak, acc, fw);
    wind_train(11, pw, spread, ak, acc, fw);
    return vec3(acc.x * wd + acc.y * perp, acc.z);
}

// Tren de costa en el píxel.
struct ShoreWave {
    float weight;  // 0 mar abierto … 1 junto a la orilla
    float phase;   // ciclos: crestas en los enteros, crecen mar adentro
    vec2 k;        // ∇phase (ciclos/m)
    float height;  // H local (m), ya saturada por la rotura
    float ratio;   // H/(γ·h) antes de saturar: > 1 la ola ya ha roto
    float runup;   // remonte de la ola que acaba de llegar (m de cota)
    float runup_max; // remonte de las olas mayores: techo de la arena mojada
    float shore_q; // ciclos desde que la última ola llegó a la orilla
    float beach;   // pendiente del fondo o de la playa (|∇calado|)
    float setup;   // sobreelevación media de la orilla por la rompiente (m)
};

// Gradiente de un canal del fondo por diferencias centrales de `steps`
// texeles: la pendiente de playa se mide a ~15 m (la de la rampa de la orilla,
// no la del escalón de berma) y el de τ a un texel.
vec2 seabed_gradient(vec2 uv, int ch, float steps) {
    float texel = steps / float(textureSize(u_seabed, 0).x);
    vec2 m = vec2(2.0 * u_domain_half) * texel * 2.0;
    vec4 xp = texture(u_seabed, uv + vec2(texel, 0.0));
    vec4 xn = texture(u_seabed, uv - vec2(texel, 0.0));
    vec4 zp = texture(u_seabed, uv + vec2(0.0, texel));
    vec4 zn = texture(u_seabed, uv - vec2(0.0, texel));
    return vec2(xp[ch] - xn[ch], zp[ch] - zn[ch]) / m;
}

// Energía efectiva: la de la banda litoral cerca de la orilla, la del mar
// abierto lejos de ella (la textura vale 0 fuera de la banda).
float sea_open_energy(vec2 de) {
    return mix(de.y, 1.0, smoothstep(8.0, 30.0, de.x));
}

// Remonte de Hunt (1959) acotado: R = β·√(H·L0), con la pendiente de playa β
// del propio calado; en costa empinada (reflejante) no pasa de ~1.2·H.
float hunt_runup(float h_wave, float beach_slope) {
    float l0 = 9.81 * u_wave_period * u_wave_period / 6.2831853;
    float r = 0.6 * beach_slope * sqrt(max(h_wave, 0.0) * l0);
    return clamp(r, 0.03, 1.2 * h_wave + 0.03);
}

// uv del dominio, calado h (m, > 0 en el mar), energía E y τ (s).
ShoreWave shore_wave(vec2 p, vec2 uv, float depth, float energy, float tau, vec2 wd) {
    ShoreWave s = ShoreWave(0.0, 0.0, vec2(0.0), 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0);
    s.weight = 1.0 - smoothstep(0.45, 0.90, tau / u_travel_cap);
    float l0 = 9.81 * u_wave_period * u_wave_period / 6.2831853;
    float along = kShoreObliquity * dot(p, wd) / l0;
    // Fase en la orilla (τ = 0): la cresta m llega a ella cuando vale m.
    float ph_shore = u_time / u_wave_period - along;
    s.phase = ph_shore + tau / u_wave_period;
    s.shore_q = fract(ph_shore);
    float h_open = u_wave_hmax * sqrt(clamp(energy, 0.0, 1.0));
    // La ola que acaba de llegar a la orilla (cresta floor(ph_shore)) fija
    // el remonte del lavado; cada cresta trae su altura (grupos de olas).
    float shore_rand = w_vnoise(vec2(floor(ph_shore) * 1.37, 0.0) + p * 0.0045);
    s.beach = clamp(length(seabed_gradient(uv, 0, 3.0)), 0.01, 0.5);
    float exposed = smoothstep(0.02, 0.15, energy);
    s.runup = hunt_runup(h_open * mix(0.55, 1.35, shore_rand), s.beach) * exposed;
    s.runup_max = hunt_runup(h_open * 1.35, s.beach) * exposed;
    // Sobreelevación por rompiente (Longuet-Higgins y Stewart 1964): el
    // tensor de radiación de las olas rotas levanta el nivel medio de la
    // orilla ≈ 0.19·H_b. La lámina del lavado oscila sobre ese nivel, no
    // sobre el del mar en reposo.
    s.setup = 0.19 * h_open * exposed;
    if (s.weight <= 0.0) {
        return s;
    }
    vec2 g_tau = seabed_gradient(uv, 2, 1.0);
    s.k = g_tau / u_wave_period - kShoreObliquity * wd / l0;
    // Unas olas rompen antes que otras: las líneas de espuma nacen y se
    // deshacen a lo largo de la costa en vez de ser bandas perfectas.
    float n = floor(s.phase + 0.5);
    float crest_rand = w_vnoise(vec2(n * 1.37, 0.0) + p * 0.0045);
    float h0 = h_open * mix(0.55, 1.35, crest_rand);
    float shoal = clamp(pow(kShoalRefDepthM / max(depth, 0.3), 0.25), 1.0, kShoalMax);
    float h = h0 * shoal;
    s.ratio = h / (u_breaker_index * max(depth, 0.02));
    s.height = min(h, u_breaker_index * max(depth, 0.0));
    return s;
}

// Cota del lavado sobre el nivel del mar en el ciclo q (ciclos desde que llegó
// la última ola): subida rápida (un cuarto del periodo) hasta setup + R y
// retirada que se acelera pendiente abajo hasta la mitad de la sobreelevación.
// Así la orilla nunca queda en seco a cota de mar en reposo: la película de
// agua cubre la línea en la que el plano del mar corta las caras del terreno.
float swash_level(ShoreWave s) {
    float up = smoothstep(0.0, 0.26, s.shore_q);
    float back = smoothstep(0.26, 1.0, s.shore_q);
    back = back * back * (3.0 - 2.0 * back);
    float low = 0.5 * s.setup;
    float high = s.setup + s.runup;
    return mix(low, high, up) - (high - low) * back;
}

// Pendiente (x, z) del tren de costa (perfil sinusoidal de altura H) con su
// varianza si no se resuelve.
vec3 shore_slope(ShoreWave s) {
    if (s.weight <= 0.0) {
        return vec3(0.0);
    }
    float kk = length(s.k);
    float lambda = 1.0 / max(kk, 1e-3);
    float resolved = 1.0 - smoothstep(0.12, 0.30, footprint_along(s.k / max(kk, 1e-3)) / lambda);
    float ak = 0.5 * s.height * 6.2831853 * kk; // pendiente máxima a·k
    // Seno del frente: la cara que mira a la orilla se empina al acercarse
    // a la rotura (perfil asimétrico de la ola que asomera).
    float th = 6.2831853 * s.phase;
    float skew = 0.35 * smoothstep(0.5, 1.0, s.ratio);
    float d_eta = -sin(th) + skew * sin(2.0 * th);
    vec2 slope = s.weight * resolved * 0.5 * s.height * 6.2831853 * d_eta * s.k;
    return vec3(slope, s.weight * 0.5 * ak * ak * (1.0 - resolved * resolved));
}

// Rizado capilar (< 1 m), isótropo y sin periodo (ruido con derivadas), que
// deriva con el viento: solo se ve de cerca; de lejos pasa a la rugosidad.
vec3 capillary_slope(vec2 p, vec2 wd, float sea_k) {
    float fp = max(length(g_pixel_xz.xy), length(g_pixel_xz.zw));
    float resolved = 1.0 - smoothstep(0.08, 0.25, fp / 0.8);
    float amp = 1.6 * sea_k;
    vec2 s = resolved > 0.0 ? ripple_slope(p * 1.2 - wd * (u_time * 0.9)) * amp * resolved
                            : vec2(0.0);
    return vec3(s, 0.5 * 0.06 * 0.06 * sea_k * sea_k * (1.0 - resolved * resolved));
}

// Normal y rugosidad del mar en p. de = (calado, energía).
WaterSurf sea_surface(vec2 p, vec2 wd, vec2 de, ShoreWave s) {
    float open_e = sea_open_energy(de);
    float sea_k = mix(0.35, 1.0, smoothstep(0.15, 0.85, open_e));
    // El mar de fondo direccional cede el sitio al tren de costa refractado.
    float swell_k = sqrt(open_e) * (1.0 - s.weight);
    vec3 dir = sea_directional(p, wd, swell_k, sea_k);
    vec3 sh = shore_slope(s);
    vec3 cap = capillary_slope(p, wd, sea_k);
    vec2 slope = dir.xy + sh.xy + cap.xy;
    vec3 n = normalize(vec3(-slope.x, 1.0, -slope.y));
    return WaterSurf(n, kMicroAlpha * kMicroAlpha + dir.z + sh.z + cap.z);
}

// Remanso del estuario y lagos: el mismo oleaje direccional (sin tren de
// costa) con la amplitud que pida quien llama.
WaterSurf sea_waves(vec2 xz, vec2 wd, float sea_k) {
    vec3 dir = sea_directional(xz, wd, sea_k * 0.5, sea_k);
    vec3 n = normalize(vec3(-dir.x, 1.0, -dir.y));
    return WaterSurf(n, kMicroAlpha * kMicroAlpha + dir.z);
}

// Reflejo del mar: Fresnel con la normal a medio camino de la vertical (las
// olas rompen el reflejo sin dispersarlo por todo el cielo). La reflectancia
// sube de kSeaReflectance junto a la cámara a kSeaGrazingRefl en incidencia
// rasante: degradado continuo del azul hondo a la bruma.
float sea_fresnel(vec3 n, vec3 view_dir, out vec3 refl) {
    vec3 n_r = normalize(mix(vec3(0.0, 1.0, 0.0), n, 0.8));
    refl = reflect(-view_dir, n_r);
    float cos_v = clamp(dot(view_dir, n_r), 0.0, 1.0);
    float k = mix(kSeaReflectance, kSeaGrazingRefl, smoothstep(0.80, 0.985, 1.0 - cos_v));
    return max((0.02 + 0.98 * pow(1.0 - cos_v, 5.0)) * k, 0.02);
}
)glsl" R"glsl(
// ESPUMA DEL TREN DE COSTA. f = fract(fase): la cresta está en f = 0 ≡ 1, la
// cara que mira a la orilla en f → 1 y lo que queda detrás de la cresta en
// f → 0. Una ola rota es un bore: rodillo blanco en su cara delantera con el
// borde nítido hacia la orilla y una estela de espuma que se deshace detrás.
// Antes de romper (H/γh de 0.7 a 1) solo blanquea la punta de la cresta.
// Entre bores queda espuma residual en la zona de rompiente. lace es el
// encaje del material (ruido): solo decide qué parte de la cobertura física
// se ve blanca, nunca dónde hay espuma.
// phase_aw = fwidth de la fase (calculado fuera, en control de flujo uniforme).
float surf_foam(ShoreWave s, vec2 p, float footprint, float lace, float phase_aw) {
    if (s.weight <= 0.0) {
        return 0.0;
    }
    float f = fract(s.phase);
    float aw = clamp(phase_aw, 0.004, 0.2);
    float edge = 0.91;
    float roller = smoothstep(edge - aw, edge + aw, f);
    float trail = exp(-f / 0.09);
    float broken = smoothstep(0.92, 1.08, s.ratio);
    float spill = smoothstep(0.75, 0.97, s.ratio) * (1.0 - broken);
    float residual = 0.16 * broken;
    // La disipación varía a lo largo de cada cresta (~25 m, distinta en cada
    // ola): el rodillo se adelgaza y se corta en tramos en vez de ser una
    // línea continua de punta a punta de la playa.
    float crest = floor(s.phase + 0.5);
    float dissipation = smoothstep(0.2, 0.65, w_vnoise(p * 0.04 + vec2(crest * 5.3, crest * 1.7)));
    roller *= mix(0.35, 1.0, dissipation);
    float band = max(roller, 0.55 * trail);
    // Varias crestas por píxel: la banda se sustituye por su media en el ciclo.
    band = mix(band, 0.16, smoothstep(0.12, 0.35, phase_aw));
    float cover = max(broken * band, 0.45 * spill * roller);
    cover = max(cover, residual) * s.weight;
    float shown = smoothstep(1.0 - cover, 1.12 - cover, lace) * smoothstep(0.0, 0.06, cover);
    // De lejos el encaje no se resuelve: queda la cobertura media.
    return mix(shown, cover * 0.85, smoothstep(0.5, 3.0, footprint));
}

// Encaje de la espuma (~3 m, ~1 m y ~0.3 m) que deriva despacio con el
// oleaje; las octavas finas recortan el borde en jirones.
float foam_lace(vec2 p, vec2 wd) {
    vec2 drift = wd * (u_time * 0.3);
    return 0.50 * w_vnoise((p - drift) * 0.33)
         + 0.32 * w_vnoise((p - drift * 1.7) * 1.05 + vec2(5.2, 1.3))
         + 0.18 * w_vnoise((p - drift * 2.3) * 3.2 + vec2(-2.7, 8.1));
}
)glsl" R"glsl(
// Cota del terreno (m) en xz a partir del calado con signo de u_seabed
// (negativo en tierra). Fuera del heightfield, fondo abisal.
float land_height(vec2 xz) {
    vec2 uv = (xz + vec2(u_domain_half)) / (2.0 * u_domain_half);
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
        return u_sea_level - 100.0;
    }
    return u_sea_level - texture(u_seabed, uv).r;
}

// Albedo medio del terreno reflejado por cota y pendiente: arena de orilla,
// bosque y prado bajo el límite del bosque, roca y pasto alpino por encima y
// nieve sobre su línea. Es una media de lo que pinta la paleta: el reflejo
// llega roto por las olas y a incidencia rasante, no se ve el detalle.
vec3 reflected_land_albedo(float y, vec3 n) {
    float rel = y - u_sea_level;
    vec3 c = mix(vec3(0.06, 0.12, 0.035), vec3(0.15, 0.22, 0.07),
                 smoothstep(0.55, 0.95, rel / u_tree_line));
    float alpine = smoothstep(0.95, 1.25, rel / u_tree_line);
    float steep = 1.0 - n.y;
    c = mix(c, vec3(0.22, 0.20, 0.17), max(alpine * smoothstep(0.15, 0.35, steep),
                                           smoothstep(0.45, 0.65, steep)));
    c = mix(c, vec3(0.78, 0.80, 0.84), smoothstep(u_snow_line, u_snow_line + 150.0, y));
    return mix(vec3(0.55, 0.50, 0.38), c, smoothstep(1.5, 4.0, rel));
}

// REFLEJO DE LA ISLA: el rayo reflejado se marcha sobre el relieve (pasos
// que crecen un 22 % hasta ~10 km) y se afina por bisección. El punto de
// corte toma el albedo medio del terreno con su luz (cielo + sol sobre la
// normal del relieve) y la perspectiva aérea del tramo agua → ladera. Sin
// esto el agua bajo la costa reflejaba el cielo pálido del horizonte.
// Devuelve (radiancia, cobertura). soft = semiancho angular (rad) del lóbulo
// de reflexión que dejan las olas no resueltas: el rayo que pasa rozando una
// ladera la refleja en parte (penumbra como la de una sombra suave). Con el
// acierto binario el reflejo del relieve salía en manchas de borde duro,
// como de aceite.
vec4 island_reflection(vec3 p, vec3 r, float soft) {
    float t_prev = 0.0;
    float t = 5.0;
    float dt = 5.0;
    bool hit = false;
    float clear = 1e9;
    float t_near = t;
    for (int i = 0; i < 30; ++i) {
        float y = p.y + r.y * t;
        if (y > u_land_top) {
            break;
        }
        float gap = (y - land_height(p.xz + r.xz * t)) / t;
        if (gap < 0.0) {
            hit = true;
            break;
        }
        if (gap < clear) {
            clear = gap;
            t_near = t;
        }
        t_prev = t;
        dt *= 1.22;
        t += dt;
    }
    float cover = hit ? 1.0 : 1.0 - smoothstep(0.0, soft, clear);
    if (cover <= 0.0) {
        return vec4(0.0);
    }
    if (hit) {
        for (int i = 0; i < 5; ++i) {
            float tm = 0.5 * (t_prev + t);
            bool below = land_height(p.xz + r.xz * tm) > p.y + r.y * tm;
            t = below ? tm : t;
            t_prev = below ? t_prev : tm;
        }
    } else {
        t = t_near;
    }
    vec3 hp = p + r * t;
    const float e = 8.0; // m: paso del gradiente (≈ 2 texeles de u_seabed)
    vec3 n = normalize(vec3(land_height(hp.xz - vec2(e, 0.0)) - land_height(hp.xz + vec2(e, 0.0)),
                            2.0 * e,
                            land_height(hp.xz - vec2(0.0, e)) - land_height(hp.xz + vec2(0.0, e))));
    vec3 lit = reflected_land_albedo(hp.y, n)
             * (0.40 + 1.10 * max(dot(n, u_sun_dir), 0.0));
    return vec4(apply_atmosphere(lit, p, hp), cover);
}
)glsl"
