#pragma once

#include "terrain/terrain_config.h"

#include <array>
#include <optional>
#include <string_view>

namespace terrain {

// Receta de un tipo de mundo: qué condiciones de contorno y qué procesos
// aplica el pipeline único. El generador consulta la receta en vez de
// preguntar por el tipo: un mundo nuevo es una fila nueva aquí más el motor
// que le falte, no una rama por etapa.
struct WorldRecipe {
    // Mar real alrededor del dominio: nivel de base de la red fluvial, costa,
    // oleaje, abrasión y plano de mar en el render. Sin océano, el dominio es
    // un RECORTE de tierra firme y los ríos salen por sus bordes.
    bool has_ocean = true;
    // Margen simulado fuera del dominio visible, en fracción de su lado por
    // cada borde. El LEM corre sobre el dominio ampliado y el nivel de base
    // queda en el borde EXTERIOR: el recorte visible corta crestas y valles
    // reales en vez de caer a cero en sus cuatro lados. 0 = sin margen.
    float sim_margin = 0.0f;
    // Motor eólico (aeolian.h): arena suelta sobre un sustrato rocoso. El LEM
    // solo talla el sustrato; la arena la reparte el autómata de Werner y la
    // amplificación conserva crestas y caras de avalancha.
    bool aeolian_sand = false;
    // Erosión hidráulica por gotas (texturiza laderas y conos de deyección).
    bool droplet_erosion = true;
    // Procesos de ladera rocosa: térmica, desprendimientos, riscos
    // estratificados y recorte de agujas.
    bool rock_slope_processes = true;
    // Ríos y lagos: sin agua superficial la hidrología queda seca.
    bool surface_water = true;
    // Color de la arena seca (RGB); {0, 0, 0} = arena de playa según clima.
    std::array<float, 3> sand_rgb{0.0f, 0.0f, 0.0f};
};

[[nodiscard]] constexpr WorldRecipe recipe_for(WorldKind kind) noexcept {
    switch (kind) {
        case WorldKind::MountainRange:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Canyon:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Dunes:
            // Erg hiperárido: ni gotas, ni ríos, ni procesos de pared; arena
            // ocre rojiza de cuarzo con pátina de óxidos de hierro (Namib).
            return {.has_ocean = false,
                    .sim_margin = 0.25f,
                    .aeolian_sand = true,
                    .droplet_erosion = false,
                    .rock_slope_processes = false,
                    .surface_water = false,
                    .sand_rgb = {0.83f, 0.55f, 0.34f}};
        case WorldKind::Moon:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Volcano:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Mars:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Jungle:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Fjord:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Island:
            break;
    }
    return {};
}

[[nodiscard]] constexpr std::string_view world_kind_name(WorldKind kind) noexcept {
    switch (kind) {
        case WorldKind::MountainRange: return "cordillera";
        case WorldKind::Canyon: return "canon";
        case WorldKind::Dunes: return "dunas";
        case WorldKind::Moon: return "luna";
        case WorldKind::Volcano: return "volcan";
        case WorldKind::Mars: return "marte";
        case WorldKind::Jungle: return "selva";
        case WorldKind::Fjord: return "fiordos";
        case WorldKind::Island: break;
    }
    return "isla";
}

// Todos los tipos de mundo, en el orden del enum.
inline constexpr std::array kAllWorldKinds{
    WorldKind::Island, WorldKind::MountainRange,
    WorldKind::Canyon, WorldKind::Dunes, WorldKind::Moon, WorldKind::Volcano, 
    WorldKind::Mars, WorldKind::Jungle, WorldKind::Fjord,
};

[[nodiscard]] constexpr std::optional<WorldKind> parse_world_kind(
    std::string_view name) noexcept {
    for (const WorldKind k : kAllWorldKinds) {
        if (world_kind_name(k) == name) {
            return k;
        }
    }
    return std::nullopt;
}

} // namespace terrain
