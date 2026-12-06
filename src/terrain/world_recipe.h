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
    // Colinillas y detalle de laderas por ruido sobre el macro. Un mundo cuyo
    // motor ya resuelve el relieve a escala de ladera (coladas con frentes y
    // levées) lo apaga: el ruido taparía la forma simulada.
    bool hillslope_noise = true;
    // Lagos en las cubetas cerradas. El terreno volcánico joven (escorias,
    // lavas fracturadas) infiltra la escorrentía: sus cráteres y las hoyas
    // entre coladas quedan secos.
    bool surface_lakes = true;
};

[[nodiscard]] constexpr WorldRecipe recipe_for(WorldKind kind) noexcept {
    switch (kind) {
        case WorldKind::MountainRange:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Canyon:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Dunes:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Moon:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Volcano:
            return {.has_ocean = false, .sim_margin = 0.25f, .hillslope_noise = false,
                    .surface_lakes = false};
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
