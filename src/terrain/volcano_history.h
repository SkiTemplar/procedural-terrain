#pragma once

#include "terrain/macro_priors.h"
#include "terrain/volcanism.h"

#include <glm/vec2.hpp>

namespace terrain {

// Historia eruptiva de un estratovolcán (mundo «volcan»): sustrato con
// pendiente regional, cientos de erupciones en orden cronológico deterministas
// por seed (coladas desde la cumbre y desde fisuras de flanco, explosiones
// con caída de piroclastos y cráter, conos de escoria adventicios) con
// épocas de erosión entre ellas, y un colapso de cumbre al final. La historia
// antigua corre en un grid grueso (~100 m) y los últimos milenios —lo que se
// ve fresco— en uno fino (~20 m) sobre el edificio ya construido.
struct VolcanoBuild {
    // Edificio final en el grid simulado del generador (lado `res`, celda
    // macro, con el margen incluido). born_yr en años de la historia.
    volcanic::Edifice edifice;
    volcanic::ErosionFields erosion;
    float present_yr = 0.0f;
    glm::vec2 summit_vent_m{0.0f};  // boca central en coordenadas de mundo
    // Balance de masa de la construcción (antes de la erosión): suma de las
    // variaciones de volumen del suelo medidas en cada erupción, frente a lo
    // emitido menos lo que salió por el borde y lo hundido por el colapso.
    double erupted_m3 = 0.0;
    double exported_m3 = 0.0;
    double subsided_m3 = 0.0;
    double built_m3 = 0.0;
    int eruptions = 0;
};

[[nodiscard]] VolcanoBuild build_volcano(const PriorsContext& ctx);

} // namespace terrain
