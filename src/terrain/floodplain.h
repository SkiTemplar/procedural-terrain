#pragma once

// Llanura de inundación construida por la historia de un río de meandros. El
// eje migra con terrain/meander.h y cada posición que ocupa deja su huella en
// una rejilla de cotas:
//  - el cauce activo talla su sección (lecho móvil: rellena y erosiona hasta
//    su perfil) y se come la orilla exterior, sea llanura o terraza;
//  - la orilla interior que el cauce abandona al migrar queda como barra de
//    punta a cota de barra; en cada crecida grande la barra recibe una cresta
//    de acreción (scroll bar), así que crestas y surcos alternan al ritmo de
//    las crecidas y de la migración;
//  - un meandro cortado conserva el lecho hondo de su eje (lago en herradura)
//    salvo en los extremos, que el cauce nuevo tapona con su barra;
//  - el desbordamiento decanta limo con una tasa que decae con la distancia
//    al cauce (Pizzuto 1987) y con la lámina que queda sobre el suelo: los
//    diques junto al cauce llegan a la cota de crecida, la llanura lejana se
//    queda baja (bajíos y cochas) y los lagos viejos se colmatan.
// La edad de cada celda es el tiempo desde su último depósito: la orilla que el
// cauce corta es superficie vieja.

#include "terrain/meander.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <cstdint>
#include <functional>
#include <vector>

namespace terrain::floodplain {

// Rejilla cuadrada: la celda (0, 0) está en `origin` (m).
struct Grid {
    int res = 0;
    float cell_m = 1.0f;
    glm::vec2 origin{0.0f};
};

// Cota de cauce lleno del valle: baja aguas abajo con la pendiente del valle.
struct Valley {
    glm::vec2 down{1.0f, 0.0f};
    glm::vec2 inlet{0.0f};
    float bankfull_at_inlet_m = 0.0f;
    float slope = 1e-4f;

    [[nodiscard]] float bankfull(glm::vec2 p) const {
        return bankfull_at_inlet_m - slope * glm::dot(p - inlet, down);
    }
};

struct Params {
    float spinup_yr = 1000.0f;      // migración sin registro: el tren de meandros se forma
    float duration_yr = 4000.0f;    // historia registrada en la rejilla
    float record_interval_yr = 1.0f;
    float overbank_interval_yr = 10.0f;
    // El cauce activo se talla esto bajo cauce lleno; la hidrología fina
    // completa el calado con la geometría hidráulica de su caudal.
    float trench_depth_m = 4.0f;
    float thalweg_depth_m = 10.0f;  // calado del eje de un meandro abandonado
    float bar_below_bankfull_m = 2.5f;
    float ridge_height_m = 1.5f;
    float flood_recurrence_yr = 5.0f;
    float flood_stage_m = 1.5f;     // lámina de crecida sobre cauce lleno
    float overbank_rate_per_yr = 1.0f / 150.0f;
    float overbank_length_m = 700.0f;
    // Fracción de esa tasa que llega a toda la llanura: la crecida la cubre
    // entera y la carga de lavado (limo y arcilla en suspensión) decanta
    // también lejos del cauce, así que un lago abandonado se colmata aunque
    // el río se haya ido.
    float overbank_far_fraction = 0.1f;
    std::uint32_t seed = 0;
};

struct Result {
    std::vector<float> z;
    std::vector<float> born_yr;     // último depósito; < 0 = nunca
    std::vector<meander::Cutoff> oxbows;
    std::vector<glm::vec2> axis;    // eje final
    float end_yr = 0.0f;
    std::size_t channel_cells = 0;  // celdas del cauce activo al final
};

// Heterogeneidad de la orilla (multiplicador de la erodibilidad) por punto.
using Heterogeneity = std::function<float(glm::vec2)>;

// Corre la historia sobre el relieve de partida `z0` (rejilla `grid`).
[[nodiscard]] Result simulate(const Grid& grid, std::vector<float> z0, const Valley& valley,
                              const Params& p, meander::Channel channel,
                              const meander::Params& mp, const Heterogeneity& heterogeneity,
                              const meander::BankDisturbance& disturbance);

} // namespace terrain::floodplain
