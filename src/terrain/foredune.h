#pragma once

#include "terrain/heightfield.h"

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace terrain {

// Duna costera (Hesp 2002; Durán y Moore 2013): el viento que entra del mar
// carga arena al cruzar la playa seca hasta saturarse y la suelta donde la
// frena la vegetación de la trasplaya. La planta crece con el enterramiento,
// así que retiene más cuanta más arena recibe, hasta que la cresta sale de su
// alcance. El cordón, los montículos (nebkhas) y los pasillos de deflación
// salen de ese acoplamiento; el ruido solo modula dónde prende la planta.
struct ForeduneInput {
    float sea_level = 0.0f;
    std::vector<std::uint8_t> sea;    // 1 = mar
    std::vector<std::uint8_t> sand;   // 1 = arena de playa seca (fuente y paso)
    std::vector<std::uint8_t> anchor; // 1 = tierra con vegetación (fija arena)
    std::vector<std::uint8_t> keep;   // 1 = no se toca (cauces y su orilla)
    glm::vec2 wind{0.0f, 0.0f};       // hacia donde sopla el viento dominante
    // Vigor de la planta colonizadora [0, 1] en (x, z) de mundo.
    std::function<float(float, float)> vigor;
};

struct ForeduneStats {
    std::size_t cells = 0;   // celdas con más de 0,25 m de arena nueva
    float max_m = 0.0f;      // espesor máximo
    double volume_m3 = 0.0;
};

// Deposita la duna sobre `hf`. Determinista: las celdas se recorren por
// distancia al mar (el sentido del transporte) y a igualdad, por índice.
ForeduneStats build_foredunes(Heightfield& hf, const ForeduneInput& in);

} // namespace terrain
