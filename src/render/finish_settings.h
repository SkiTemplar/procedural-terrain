#pragma once

namespace render {

// Interruptores del acabado de imagen (render/post_process.h). Con todos
// apagados la escena se dibuja directamente sobre el destino, con la curva
// tonal dentro de cada material.
struct FinishSettings {
    bool bloom = true; // HDR: resplandor de lo que supera el blanco
    bool grade = true; // gradación de color propia de cada mundo
    bool ground_fog = true; // bruma baja en valles, ríos y selva
    bool ambient_occlusion = true; // sombra de contacto en huecos y pies de tronco
    bool sun_rays = true; // haces de sol entre las copas, en la bruma

    [[nodiscard]] bool any() const { return bloom || grade || ground_fog || ambient_occlusion || sun_rays; }
};

} // namespace render
