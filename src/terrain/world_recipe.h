#pragma once

#include "terrain/terrain_config.h"

#include <array>
#include <optional>
#include <string_view>

namespace terrain {

// Motor que produce el relieve de base.
enum class ReliefEngine : std::uint8_t {
    Lem,     // uplift + stream power (FastScape) y amplificación a la malla fina
    Impacts, // bombardeo de impactos con degradación difusiva (terrain/impacts.h)
};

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
    ReliefEngine relief = ReliefEngine::Lem;
    // Agua líquida: erosión por gotas, hidrología (ríos y lagos) y lámina de
    // agua en el render.
    bool has_water = true;
    // Atmósfera: precipitación, nieve, cielo con dispersión, bruma y nubes.
    // Sin ella el cielo es negro, las sombras solo reciben el rebote del suelo
    // y el sol llega sin enrojecer.
    bool has_atmosphere = true;
    // Vida: suelo, pradera, bosque, vegetación instanciada y césped. Sin ella
    // la superficie es regolito, roca y derrubio (terrain/barren.h).
    bool has_life = true;
    // Altura del sol de la escena (grados): la luz horneada y la del render.
    // 30 = kSunAltitudeDeg (generator.h), el sol canónico de la isla.
    float sun_altitude_deg = 30.0f;
    // Bancos de estrato remapeados sobre las laderas empinadas (sharpen_crags).
    // Un mundo cuya serie estratificada ya entra en el LEM lo apaga: sus
    // cantiles salen de la erosión diferencial, no de un remapeo de cotas.
    bool crag_terraces = true;
    // Detalle de laderas por ruido tras el LEM (decenas de metros en las
    // laderas medias). Con estratos lo apaga: ondularía los cantiles fuera de
    // sus capas y levantaría presas en el fondo estrecho de los cañones.
    bool slope_detail = true;
    // El agua que el LEM drena desde el margen simulado (y desde una cuenca
    // exterior) entra en la hidrología fina por la celda del borde del
    // recorte por la que cruza: el río que entra ya trae su caudal.
    bool exterior_inflow = false;
    // Neveros anclados al relieve (paleta): con la línea de nieve sobre la
    // cumbre, el último tercio del relieve guarda neveros en umbría, como en
    // una isla atlántica de cumbres bajas. En un clima árido y cálido no hay
    // nieve que guardar, aunque la meseta esté a 2000 m.
    bool relief_snowfields = true;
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
            return {.has_ocean = false,
                    .sim_margin = 0.25f,
                    .crag_terraces = false,
                    .slope_detail = false,
                    .exterior_inflow = true,
                    .relief_snowfields = false};
        case WorldKind::Dunes:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Moon:
            // Sin agua, aire ni vida; el sol bajo de las fotos del Apolo
            // (alunizajes con el sol a 10-20°) marca el relieve.
            return {.has_ocean = false, .sim_margin = 0.0f,
                    .relief = ReliefEngine::Impacts, .has_water = false,
                    .has_atmosphere = false, .has_life = false,
                    .sun_altitude_deg = 14.0f};
        case WorldKind::Volcano:
            return {.has_ocean = false, .sim_margin = 0.25f, .hillslope_noise = false,
                    .surface_lakes = false};
        case WorldKind::Mars:
            return {.has_ocean = false, .sim_margin = 0.25f};
        case WorldKind::Jungle:
            // Llanura aluvial: el río entra con el caudal de su cuenca exterior;
            // no hay roca desnuda que estratificar ni nieve que guardar.
            return {.has_ocean = false,
                    .sim_margin = 0.25f,
                    .crag_terraces = false,
                    .exterior_inflow = true,
                    .relief_snowfields = false};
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
