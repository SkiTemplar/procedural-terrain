#pragma once

#include "terrain/generator.h"

#include <vector>

namespace terrain {

// OLEAJE DE COSTA (T3): tiempo de viaje de la ola hasta la orilla, sin OpenGL.
//
// La ola se propaga con la celeridad de fase de la teoría lineal,
// c(h) = L(h)/T, con L(h) de la relación de dispersión ω² = g·k·tanh(k·h)
// (aproximación explícita de Fenton y McKee 1990). En aguas profundas
// c = g·T/2π y en someras c → √(g·h): la ola se frena al subir el fondo. El
// tiempo de viaje τ(x) hasta la orilla cumple la ecuación eikonal
// |∇τ| = 1/c(h(x)) (principio de Fermat), así que sus isócronas son los
// frentes de ola: se REFRACTAN solas hasta quedar paralelas a la costa, se
// apiñan al bajar el calado (λ = c·T se acorta) y rodean islotes y cabos. El
// shader dibuja la cresta donde (t + τ)/T es entero: avanza hacia la orilla.
//
// La eikonal se resuelve con Dijkstra sobre una vecindad de 16 (pasos de
// caballo incluidos: error de anisotropía < 3 %) desde la línea de costa, con
// posición sub-texel del cruce por cero del calado, y se acota a
// kShoreTravelCapS: más allá manda el oleaje de mar abierto.
inline constexpr float kShoreWavePeriodS = 8.0f;  // mar de fondo con H_s ≈ 1.5 m
inline constexpr float kShoreTravelCapS = 40.0f;  // 5 periodos (~400 m de costa)
inline constexpr float kGravityMs2 = 9.81f;

// Celeridad de fase (m/s) de una ola de periodo T en calado h (m).
[[nodiscard]] float wave_celerity(float depth_m, float period_s);

// Campos del dominio que lee el shader del mar, a res² muestras.
struct SeabedField {
    int res = 0;
    std::vector<float> depth_m;   // calado con signo (negativo en tierra)
    std::vector<float> energy;    // energía de oleaje [0,1] (coast.h)
    std::vector<float> travel_s;  // τ hasta la orilla; kShoreTravelCapS lejos de ella
};

// τ por muestra para un calado con signo en una rejilla res² de paso cell_m.
// Tierra: 0. Mar no alcanzado dentro del tope: kShoreTravelCapS.
[[nodiscard]] std::vector<float> wave_travel_time(const std::vector<float>& depth_m, int res,
                                                  float cell_m, float period_s);

// Muestrea el heightfield en el CENTRO de cada texel, (i + ½)/res del lado, con
// interpolación bilineal, y calcula τ. Es la posición a la que la GPU asigna el
// texel, así que el shader lee con uv = (p + lado/2)/lado sin corregir nada. En
// una pared de fiordo, desplazar la muestra una celda son metros de cota: la
// lámina de lavado creía sumergida una franja de 2 m de roca.
[[nodiscard]] SeabedField compute_seabed_field(const TerrainData& data, int res);

} // namespace terrain
