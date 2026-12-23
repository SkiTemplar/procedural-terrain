#pragma once

#include "terrain/heightfield.h"
#include "terrain/hydrology.h"

#include <cstddef>
#include <span>
#include <vector>

namespace terrain {

// SECCIÓN DE LOS TORRENTES. El cauce se talla con discos centrados en las
// celdas del camino D8 y cada celda se queda con la cota más baja que la
// reclama. En llano no se nota, pero en una pared el camino baja 5 m por celda
// y avanza en zigzag: a un lado del eje quedaba la cota del disco de aguas
// abajo y al otro la de aguas arriba, y la lámina se plegaba sobre esos
// escalones hasta decenas de metros. Una corriente que ha labrado su cauce lo
// tiene perpendicular a sí misma: aquí lecho y lámina de cada celda pasan a
// ser los del punto más cercano del eje suavizado.
//
// Antes, el afluente que corre pegado a un río mayor entra en él donde lo toca.
//
// La roca que se repone es solo la que los discos habían cortado de más: nunca
// sube del terreno sin tallar (`uncarved`). El cambio entra de forma gradual
// con la pendiente, así que los ríos tendidos no cambian.
struct TorrentParams {
    float river_threshold;              // caudal mínimo de río (celdas)
    float trunk_flow;                   // desde aquí, río alóctono: no se toca
    float sea_level;
    std::span<const float> width_m;     // anchura de cauce lleno por celda
    std::span<const float> uncarved;    // cota antes de tallar los cauces
};

void shape_torrent_sections(Heightfield& hf, Hydrology& out,
                            const std::vector<std::size_t>& order,
                            std::vector<std::size_t> downstream, const TorrentParams& p);

// Un río no se queda a seco a medio camino: donde el tallado o el desplome de
// las orillas dejaron sin lámina la celda siguiente, el agua sigue por ella
// encajada en su lecho. Un umbral solo se corta hasta unos metros.
void rewet_dry_reaches(Heightfield& hf, Hydrology& out, const std::vector<std::size_t>& order,
                       const std::vector<std::size_t>& downstream, const TorrentParams& p);

} // namespace terrain
