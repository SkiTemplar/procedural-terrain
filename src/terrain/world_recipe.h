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

// Cielo del render: parámetros físicos del modelo de dispersión simple
// (render/atmosphere_glsl.h) y de la luz de exterior. Los valores por defecto
// son los de la Tierra, idénticos a las constantes históricas del shader. Un
// mundo sin atmósfera (has_atmosphere = false) no lo usa.
struct SkyParams {
    // β de Rayleigh relativo al aire terrestre a nivel del mar (proporcional
    // a la densidad de la columna y a la sección eficaz del gas).
    float rayleigh_scale = 1.0f;
    // Aerosol (Mie): β de dispersión y de extinción por canal (R, G, B) a
    // la cota 0, altura de escala y parámetro de asimetría de la fase. La
    // diferencia entre extinción y dispersión es la absorción del aerosol.
    std::array<float, 3> aerosol_scatter_per_m{21e-6f, 21e-6f, 21e-6f};
    std::array<float, 3> aerosol_extinction_per_m{21e-6f / 0.9f, 21e-6f / 0.9f,
                                                  21e-6f / 0.9f};
    float aerosol_scale_height_m = 1200.0f;
    float aerosol_g = 0.76f;
    // Radio aparente del disco solar (rad): 0.27° a 1 UA.
    float sun_angular_radius_rad = 0.00465f;
    // Nubes de agua (cúmulos) y bruma de valle de gotas: 1 = las del
    // panel, 0 = ninguna (sin agua en la atmósfera).
    float water_clouds = 1.0f;
    float valley_fog = 1.0f;
    // Luz de exterior del terreno: color del cielo y del rebote del suelo
    // en el ambiente hemisférico y color de la luz directa del sol.
    std::array<float, 3> ambient_sky_rgb{0.56f, 0.68f, 0.90f};
    std::array<float, 3> ambient_ground_rgb{0.30f, 0.31f, 0.26f};
    std::array<float, 3> sun_rgb{1.0f, 0.94f, 0.82f};
    // Albedo de la llanura que continúa el recorte bajo el horizonte;
    // {0, 0, 0} = océano abierto.
    std::array<float, 3> horizon_ground_rgb{0.0f, 0.0f, 0.0f};
    // Semiplano de mar abierto de un recorte de costa (nx, nz, c): la llanura
    // solo continúa por el lado de tierra. No es de la receta: lo mide el
    // mundo generado (terrain::open_sea_halfplane) y lo rellena el render.
    std::array<float, 3> open_sea{0.0f, 0.0f, 0.0f};
};

// Color del regolito de un mundo sin vida (regolith_palette.h): matiz del
// material oscuro y del claro y albedos entre los que se pasa de uno a otro.
// Por defecto, el regolito lunar (basalto de mar y anortosita).
struct RegolithColor {
    std::array<float, 3> dark_tint{0.96f, 0.96f, 0.97f};
    std::array<float, 3> bright_tint{1.00f, 0.97f, 0.92f};
    float dark_albedo = 0.08f;
    float bright_albedo = 0.14f;
};

// Marte: atmósfera de CO₂ de 6 mbar (Rayleigh ~1.5 % del terrestre) cargada
// de polvo en suspensión con espesor óptico ~0.5 y altura de escala de
// ~11 km. El polvo (óxidos de hierro, ~1.5 µm) dispersa casi todo el rojo y
// absorbe parte del azul (albedo de dispersión simple 0.97 / 0.86 / 0.66,
// Wolff et al. 2009): de ahí el cielo caramelo y la bruma rojiza del
// horizonte. A 1.52 UA el disco solar mide 0.18°.
inline constexpr SkyParams kMarsSky{
    .rayleigh_scale = 0.015f,
    .aerosol_scatter_per_m = {4.4e-5f, 3.9e-5f, 3.0e-5f},
    .aerosol_extinction_per_m = {4.5e-5f, 4.5e-5f, 4.5e-5f},
    .aerosol_scale_height_m = 11000.0f,
    .aerosol_g = 0.65f,
    .sun_angular_radius_rad = 0.00305f,
    .water_clouds = 0.0f,
    .valley_fog = 0.0f,
    // Con τ = 0.5 de polvo y el sol a 24° solo llega directo el 30 % de la luz:
    // el cielo, difuso, alumbra las umbrías mucho más que en la Tierra.
    .ambient_sky_rgb = {1.20f, 1.03f, 0.88f},
    .ambient_ground_rgb = {0.34f, 0.25f, 0.18f},
    .sun_rgb = {1.0f, 0.93f, 0.84f},
    .horizon_ground_rgb = {0.46f, 0.28f, 0.17f},
};

// Regolito marciano: el polvo brillante (albedo ~0.25) es ocre anaranjado
// por la hematita nanofase; la arena y el basalto sin polvo (~0.10), gris
// pardo oscuro.
inline constexpr RegolithColor kMarsRegolith{
    .dark_tint = {0.86f, 0.74f, 0.64f},
    .bright_tint = {1.00f, 0.66f, 0.44f},
    .dark_albedo = 0.12f,
    .bright_albedo = 0.24f,
};

// Cielos con llanura bajo el horizonte para los recortes de tierra firme (sin
// océano): el horizonte continúa el paisaje en vez de caer en mar azul.
inline constexpr SkyParams kRangeSky{
    .horizon_ground_rgb = {0.32f, 0.36f, 0.30f},
};
inline constexpr SkyParams kCanyonSky{
    .water_clouds = 0.30f,
    .valley_fog = 0.25f,
    .horizon_ground_rgb = {0.58f, 0.37f, 0.25f},
};
inline constexpr SkyParams kDesertSky{
    .water_clouds = 0.15f,
    .valley_fog = 0.20f,
    .ambient_ground_rgb = {0.42f, 0.31f, 0.21f},
    .horizon_ground_rgb = {0.74f, 0.50f, 0.31f},
};
inline constexpr SkyParams kVolcanoSky{
    .horizon_ground_rgb = {0.26f, 0.32f, 0.22f},
};
// Costa glaciar: tierra adentro continúa la meseta de roca y tundra.
inline constexpr SkyParams kFjordSky{
    .horizon_ground_rgb = {0.33f, 0.36f, 0.33f},
};
inline constexpr SkyParams kJungleSky{
    // Bajo un dosel cerrado casi toda la luz llega difusa y teñida: hoja
    // sobre hoja, la copa la reparte en verde y el suelo la devuelve cálida.
    .ambient_sky_rgb = {0.66f, 0.82f, 0.86f},
    .ambient_ground_rgb = {0.46f, 0.50f, 0.32f},
    .horizon_ground_rgb = {0.14f, 0.27f, 0.12f},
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
    // Ríos aluviales en equilibrio: el cauce lo construye el motor del mundo
    // y la hidrología fina no corta su lecho; la lámina es la del remanso.
    bool graded_rivers = false;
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
    // Zócalo cristalino (gneis, granito): la roca desnuda no lleva estratos
    // sedimentarios ni matiz de cota, sino el gris de la roca sana y la
    // foliación casi vertical del basamento.
    bool crystalline_basement = false;
    // Color de la arena seca (RGB); {0, 0, 0} = arena de playa según clima.
    std::array<float, 3> sand_rgb{0.0f, 0.0f, 0.0f};
    // Historia posterior al relieve del LEM (worlds/mars.h): impactos que
    // caen sobre el relieve ya tallado y arena eólica atrapada en sus
    // depresiones.
    bool late_history = false;
    // Normales a resolución nativa sin el suavizado cartoon de ~10 m: preserva
    // aristas de cantiles estratificados, crestas de dunas y levées de lava.
    bool sharp_normals = false;
    // Carga en suspensión del agua dulce [0,1]: 1 = río de aguas blancas,
    // opaco y ocre (render/water_shaders.h); 0 = agua clara.
    float river_sediment = 0.0f;
    SkyParams sky{};
    RegolithColor regolith{};
};

[[nodiscard]] constexpr WorldRecipe recipe_for(WorldKind kind) noexcept {
    switch (kind) {
        case WorldKind::MountainRange:
            return {.has_ocean = false, .sim_margin = 0.25f, .sky = kRangeSky};
        case WorldKind::Canyon:
            return {.has_ocean = false,
                    .sim_margin = 0.25f,
                    .crag_terraces = false,
                    .slope_detail = false,
                    .exterior_inflow = true,
                    .relief_snowfields = false,
                    .sharp_normals = true,
                    .sky = kCanyonSky};
        case WorldKind::Dunes:
            // Erg hiperárido: ni gotas, ni ríos, ni procesos de pared, ni
            // neveros; sol rasante (20°) que marca las caras de avalancha y
            // arena ocre rojiza de cuarzo con pátina de óxidos (Namib).
            return {.has_ocean = false,
                    .sim_margin = 0.25f,
                    .sun_altitude_deg = 20.0f,
                    .relief_snowfields = false,
                    .aeolian_sand = true,
                    .droplet_erosion = false,
                    .rock_slope_processes = false,
                    .surface_water = false,
                    .sand_rgb = {0.83f, 0.55f, 0.34f},
                    .sharp_normals = true,
                    .sky = kDesertSky};
        case WorldKind::Moon:
            // Sin agua, aire ni vida; el sol bajo de las fotos del Apolo
            // (alunizajes con el sol a 10-20°) marca el relieve.
            return {.has_ocean = false, .sim_margin = 0.0f,
                    .relief = ReliefEngine::Impacts, .has_water = false,
                    .has_atmosphere = false, .has_life = false,
                    .sun_altitude_deg = 14.0f, .sharp_normals = true};
        case WorldKind::Volcano:
            // Los barrancos los talla la historia del edificio
            // (volcano_erosion.cpp). La lluvia sobre escoria y ceniza se
            // infiltra: con las gotas, todo el cono salía peinado en surcos
            // iguales y equiespaciados.
            return {.has_ocean = false, .sim_margin = 0.25f, .hillslope_noise = false,
                    .surface_lakes = false, .droplet_erosion = false, .sharp_normals = true,
                    .sky = kVolcanoSky};
        case WorldKind::Mars:
            // Sin agua líquida ni vida hoy; el cañón y los estratos son de
            // la época fluvial antigua (worlds/mars.cpp) y la superficie
            // lleva cráteres posteriores y arena basáltica oscura.
            return {.has_ocean = false, .sim_margin = 0.25f, .has_water = false,
                    .has_life = false, .sun_altitude_deg = 24.0f,
                    .crag_terraces = false, .slope_detail = false,
                    .relief_snowfields = false, .hillslope_noise = false,
                    .surface_lakes = false, .droplet_erosion = false,
                    .surface_water = false, .late_history = true, .sharp_normals = true,
                    .sky = kMarsSky, .regolith = kMarsRegolith};
        case WorldKind::Jungle:
            // Llanura aluvial: el río entra con el caudal de su cuenca exterior;
            // no hay roca desnuda que estratificar ni nieve que guardar. El
            // relieve de metros (cauce, barras, diques, surcos) lo trae
            // simulado la historia del río: ni ruido de ladera ni gotas ni
            // procesos de pared rocosa, que lo taparían o lo llenarían de pozas.
            return {.has_ocean = false,
                    .sim_margin = 0.25f,
                    .crag_terraces = false,
                    .slope_detail = false,
                    .exterior_inflow = true,
                    .relief_snowfields = false,
                    .hillslope_noise = false,
                    .graded_rivers = true,
                    .droplet_erosion = false,
                    .rock_slope_processes = false,
                    .river_sediment = 1.0f,
                    .sky = kJungleSky};
        case WorldKind::Fjord:
            // Costa glaciar: valles en U tallados por el hielo y ahogados por
            // la transgresión postglaciar; roca cristalina sin terrazas.
            return {.has_ocean = true,
                    .sim_margin = 0.3f,
                    .crag_terraces = false,
                    .crystalline_basement = true,
                    .sky = kFjordSky};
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
