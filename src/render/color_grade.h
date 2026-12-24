#pragma once

#include "terrain/world_recipe.h"

#include <glm/glm.hpp>

namespace render {

// Gradación final sobre la salida de ACES. Los tintes multiplican el color
// según su luminancia (sombras y luces) y se normalizan a luminancia 1: solo
// cambian el tono, no la exposición. Los valores por defecto son la gradación
// común, la que queda con el interruptor apagado.
struct ColorGrade {
    float exposure = 1.0f;
    float saturation = 1.10f;
    float contrast = 0.22f; // peso de la curva S
    glm::vec3 shadow_tint{1.0f};
    glm::vec3 highlight_tint{1.0f};
};

// Tinte con luminancia 1 (Rec. 709).
[[nodiscard]] inline glm::vec3 unit_luma(const glm::vec3& tint) {
    return tint / glm::dot(tint, glm::vec3{0.2126f, 0.7152f, 0.0722f});
}

// Gradación de cada mundo: refuerza la luz de su clima.
[[nodiscard]] inline ColorGrade grade_for(terrain::WorldKind kind) {
    using terrain::WorldKind;
    const auto make = [](float exposure, float saturation, float contrast, glm::vec3 shadows,
                         glm::vec3 highlights) {
        return ColorGrade{exposure, saturation, contrast, unit_luma(shadows),
                          unit_luma(highlights)};
    };
    switch (kind) {
        case WorldKind::Island: // luz atlántica: sombra marina, luz cálida
            return make(1.0f, 1.12f, 0.27f, {0.93f, 0.99f, 1.10f}, {1.02f, 1.00f, 0.97f});
        case WorldKind::MountainRange: // aire seco de altura
            return make(1.0f, 1.08f, 0.32f, {0.91f, 0.98f, 1.14f}, {1.01f, 1.00f, 0.98f});
        case WorldKind::Canyon: // arenisca al sol, sombra violácea
            return make(1.0f, 1.10f, 0.32f, {0.97f, 0.96f, 1.12f}, {1.04f, 1.00f, 0.94f});
        case WorldKind::Dunes:
            return make(1.0f, 1.06f, 0.30f, {0.98f, 0.96f, 1.09f}, {1.03f, 1.00f, 0.95f});
        case WorldKind::Moon: // película en blanco y negro del Apolo
            return make(1.0f, 0.80f, 0.38f, glm::vec3{1.0f}, glm::vec3{1.0f});
        case WorldKind::Volcano:
            return make(1.0f, 1.08f, 0.32f, {0.94f, 0.98f, 1.09f}, {1.02f, 1.00f, 0.97f});
        case WorldKind::Mars:
            return make(1.0f, 0.90f, 0.30f, {1.02f, 0.99f, 0.97f}, {1.02f, 1.00f, 0.96f});
        case WorldKind::Jungle: // bajo el dosel, sombra verde azulada y claros dorados
            return make(1.10f, 1.04f, 0.24f, {0.92f, 1.00f, 1.08f}, {1.03f, 1.00f, 0.95f});
        case WorldKind::Fjord: // cielo alto del norte: fría y contenida
            return make(1.0f, 1.00f, 0.32f, {0.88f, 0.99f, 1.16f}, {1.00f, 1.00f, 1.01f});
    }
    return {};
}

} // namespace render
