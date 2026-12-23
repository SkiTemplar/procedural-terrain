#pragma once

namespace render {

// Interruptores del acabado de imagen (render/post_process.h). Con todos
// apagados la escena se dibuja directamente sobre el destino, con la curva
// tonal dentro de cada material.
struct FinishSettings {
    bool bloom = true; // HDR: resplandor de lo que supera el blanco
    bool grade = true; // gradación de color propia de cada mundo
    bool ground_fog = true; // bruma baja en valles, ríos y selva

    [[nodiscard]] bool any() const { return bloom || grade || ground_fog; }
};

} // namespace render
