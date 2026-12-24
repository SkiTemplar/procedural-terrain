#pragma once

// Biomas (T7): la clasificación de Whittaker/Holdridge aplicada al clima que
// el pipeline ya simula. No hay tabla por tipo de mundo: la temperatura del
// mes cálido (cota con el gradiente ambiental y microclima), la amplitud
// térmica anual, la precipitación regional (advección orográfica × lluvia
// media del mundo) y la evapotranspiración potencial de Thornthwaite deciden
// el bioma zonal; el encharcamiento lo cambia a humedal. Cada bioma es una
// fila de datos: cobertura de dosel, densidades, colores del suelo y especies
// con su nicho.

#include <glm/vec3.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace terrain {

enum class Biome : std::uint8_t {
    Tundra,          // tundra y prado alpino: el mes cálido no llega a 10 °C
    Boreal,          // bosque boreal de coníferas: < 4 meses sobre 10 °C
    TemperateForest, // bosque templado caducifolio o mixto
    Steppe,          // pradera y estepa de gramíneas y matas
    Mediterranean,   // matorral mediterráneo / chaparral (invierno suave)
    Woodland,        // bosque abierto de sabina y pino piñonero
    Desert,          // desierto: agua / PET < 0.2
    Savanna,         // sabana tropical
    TropicalDry,     // bosque tropical seco (estacional)
    Rainforest,      // selva lluviosa
    Wetland,         // humedal: suelo encharcado
};
inline constexpr std::size_t kBiomeCount = static_cast<std::size_t>(Biome::Wetland) + 1;

// Pradera atlántica de la isla: la referencia con la que la paleta original
// calibró el color de las herbáceas (el de otros biomas se expresa frente a
// este).
inline constexpr glm::vec3 kAtlanticGrass{0.42f, 0.62f, 0.28f};

// Especies por nombre estable: el registro de mallas (veg/species_registry)
// las traduce a modelos; cambiar un modelo no toca la ecología.
enum class Species : std::uint8_t {
    ConiferSpruce,
    ConiferPine,
    BroadleafOak,
    BroadleafBirch,
    BroadleafCottonwood, // álamo y sauce de ribera (freatofitos)
    Juniper,
    ShrubSage,
    CactusSaguaro,
    Palm,
    TropicalKapok,
    TropicalUnderstory,
    TropicalFern, // helecho de suelo de selva
    TropicalCanopy, // árbol del dosel cerrado de la selva
    TropicalIpe,    // árbol en flor (guayacán, lapacho, jacarandá)
    DeadSnag,
    Boulder,
    // Selva: estratos bajo, entre y sobre el dosel.
    TropicalLiana,       // lianas y epífitas sobre un árbol de dosel
    TropicalStrangler,   // higuera estranguladora
    TropicalAcai,        // palmera multicaule de suelo encharcable
    TropicalWalkingPalm, // palmera de raíces zancudas
    TropicalTreefern,
    TropicalHeliconia,
    TropicalAroid,       // filodendros de hoja grande
    TropicalBamboo,      // guadua de claros y orillas
    TropicalDeadfall,    // tronco caído con musgo
    TropicalWaterlily,   // victoria amazónica
    // Islas atlánticas: costa, landa, sotobosque y ribera.
    AtlanticWindpine,    // pino abanderado por el viento
    AtlanticBeech,
    AtlanticWillow,
    AtlanticHazel,
    AtlanticGorse,
    AtlanticHeather,
    AtlanticBracken,
    AtlanticMarram,      // barrón de duna
    AtlanticReed,        // carrizo y espadaña
    AtlanticDriftwood,
    AtlanticDeadfall,    // conífera caída
};
inline constexpr std::size_t kSpeciesCount =
    static_cast<std::size_t>(Species::AtlanticDeadfall) + 1;

// Porte: decide en qué tirada de la vegetación entra la especie.
enum class GrowthForm : std::uint8_t {
    Tree,
    Shrub,
    Climber,  // vive sobre un árbol: comparte su posición y su escala
    Floating, // hoja flotante sobre agua quieta
    Emergent, // helófito: raíz en la orilla o en agua somera
    Strand,   // playa: vegetación de duna y madera de deriva
    Deadwood, // tronco caído
};

struct SpeciesInfo {
    std::string_view name; // nombre estable (assets/models/<name>.*)
    GrowthForm form = GrowthForm::Tree;
};

[[nodiscard]] const SpeciesInfo& species_info(Species s) noexcept;
[[nodiscard]] std::optional<Species> parse_species(std::string_view name) noexcept;

// Nicho de un individuo dentro de su bioma.
struct Niche {
    float riparian = 0.0f;    // [0,1] freático del cauce al alcance de la raíz
    float shade = 0.0f;       // [-1,1] umbría (+1) frente a solana (−1)
    float cold = 0.0f;        // [0,1] 0: ≥ 8 meses sobre 10 °C, 1: ninguno
    float rocky = 0.0f;       // [0,1] suelo somero y pedregoso (pendiente)
    float continental = 0.5f; // [0,1] amplitud térmica anual (5 K → 0, 30 K → 1)
    float coast = 0.0f;       // [0,1] viento salino: cerca del mar y sin abrigo
    float bank = 0.0f;        // [0,1] borde mismo de un río o un lago
    float gap = 0.0f;         // [0,1] claro del dosel (luz en el suelo)
};

// Peso lineal en el nicho: base + Σ afinidad·desviación, recortado a ≥ 0. Las
// desviaciones están centradas (cold − 0.5, continental − 0.5) salvo ribera,
// umbría, roca, costa, orilla y claro, que valen 0 en el sitio medio.
struct SpeciesWeight {
    Species species = Species::ConiferPine;
    float base = 0.0f;
    float riparian = 0.0f;
    float shade = 0.0f;
    float cold = 0.0f;
    float rocky = 0.0f;
    float continental = 0.0f;
    float coast = 0.0f;
    float bank = 0.0f;
    float gap = 0.0f;
};

struct BiomeTraits {
    std::string_view name;
    glm::vec3 legend{0.0f};       // color fijo del volcado de biomas
    float canopy_max = 1.0f;      // cobertura de dosel máxima (tope de forest_density)
    float riparian_canopy = 0.0f; // dosel máximo del bosque de galería
    float tree_density = 1.0f;    // pies por área frente al bosque de referencia
    float shrub_density = 0.0f;   // probabilidad de mata leñosa por celda
    float grass_cover = 1.0f;     // [0,1] cobertura herbácea (matas y césped)
    float bare_soil = 0.0f;       // [0,1] suelo desnudo en el sitio medio
    float drought_bare = 0.0f;    // [0,1] cuánto abre el déficit local el suelo
    // Años que tarda la sucesión primaria en cerrar el dosel sobre una
    // superficie nueva (colada, piroclasto): colonización, no suelo.
    float succession_yr = 1000.0f;
    glm::vec3 grass_color{0.0f};  // herbáceas en el sitio medio
    glm::vec3 floor_color{0.0f};  // suelo bajo el dosel cerrado
    glm::vec3 litter_color{0.0f}; // hojarasca entre copas
    std::span<const SpeciesWeight> species;
};

[[nodiscard]] const BiomeTraits& biome_traits(Biome b) noexcept;

// Clima de un sitio para la clasificación.
struct BiomeClimate {
    float warm_month_c = 15.0f;   // T media del mes cálido
    float annual_range_c = 20.0f; // mes cálido − mes frío
    float precip_mm = 800.0f;     // precipitación anual
    float pet_mm = 600.0f;        // evapotranspiración potencial anual
};

// Clima a partir de la media anual (forma del diagrama de Whittaker), con la
// PET de Thornthwaite de ecology.h.
[[nodiscard]] BiomeClimate biome_climate_from_mean(float mean_annual_c, float precip_mm,
                                                   float annual_range_c) noexcept;

// Meses con media sobre 10 °C (estación de crecimiento de Köppen) con un ciclo
// anual sinusoidal: continua en [0, 12].
[[nodiscard]] float growing_months(float warm_month_c, float annual_range_c) noexcept;

// Índice de aridez de la UNEP: precipitación / PET.
[[nodiscard]] float aridity_index(const BiomeClimate& c) noexcept;

// Bioma zonal (sin encharcamiento) del clima: función pura.
[[nodiscard]] Biome classify_biome(const BiomeClimate& c) noexcept;

// Bioma del sitio: el zonal o humedal si el suelo está encharcado.
[[nodiscard]] Biome classify_site(const BiomeClimate& c, float waterlog) noexcept;

// Coldness del nicho (0: ≥ 8 meses sobre 10 °C, 1: ninguno).
[[nodiscard]] float niche_cold(float warm_month_c, float annual_range_c) noexcept;
[[nodiscard]] float niche_continental(float annual_range_c) noexcept;

// Especie de porte `form` para el nicho; `u` ∈ [0,1) elige en la distribución
// acumulada de pesos. Vacío si el bioma no tiene especies de ese porte o
// ninguna cabe en el nicho.
[[nodiscard]] std::optional<Species> pick_species(Biome b, GrowthForm form,
                                                  const Niche& niche, float u) noexcept;

// Peso de cada especie del bioma en el nicho (para censos del volcado).
[[nodiscard]] std::array<float, kSpeciesCount> species_weights(Biome b, GrowthForm form,
                                                               const Niche& niche) noexcept;

// Dosel máximo del sitio: el del bioma, el de galería en la ribera y la
// sucesión primaria sobre una superficie joven.
[[nodiscard]] float canopy_cap(Biome b, float riparian, float surface_age_yr) noexcept;

// Lo que el bioma pone en el color del suelo. Se mezcla entre biomas vecinos
// (ecotono), así que va aparte de la tabla.
struct GroundLook {
    glm::vec3 grass{0.0f};
    glm::vec3 floor{0.0f};
    glm::vec3 litter{0.0f};
    float bare_soil = 0.0f;
    float drought_bare = 0.0f;
    float grass_cover = 1.0f;
    float succession_yr = 1000.0f;
    float gap_regrowth = 0.0f; // gap_regrowth() del bioma
    float heath_cover = 0.0f;  // heath_cover() del bioma
    float scrub_cover = 0.0f;  // scrub_cover() del bioma
};

// Suelo que tapa de media el matorral de los biomas secos [0, 1].
[[nodiscard]] float scrub_cover(Biome b) noexcept;

[[nodiscard]] GroundLook ground_look(Biome b) noexcept;

// Fracción de suelo desnudo visible [0, 0.9]: la del bioma, la que abre el
// déficit hídrico local (1 − ET/PET) y la de una superficie que la sucesión
// primaria aún no ha cubierto. El dosel la cierra.
[[nodiscard]] float bare_soil_fraction(const GroundLook& look, float dryness,
                                       float surface_age_yr, float canopy) noexcept;

// Un depósito aluvial reciente (barra de arena y limo) lo cierra la cubierta
// herbácea en esta fracción del tiempo de sucesión del bioma, y el matorral
// en esta otra: la hierba llega en pocos años, mucho antes que el dosel.
inline constexpr float kAlluvialHerbFrac = 0.15f;
inline constexpr float kAlluvialShrubFrac = 0.40f;

// Avance [0, 1] de una etapa de la sucesión primaria sobre una superficie de
// edad `surface_age_yr`: `stage_frac` es la fracción del tiempo de sucesión
// del bioma que tarda esa etapa en cerrarse (1 = el dosel).
[[nodiscard]] float cover_succession(Biome b, float surface_age_yr, float stage_frac) noexcept;

// Mezcla de especies del dosel [0, 1]: fracción de árboles cuya especie se
// tira pie a pie en vez de por rodal. Un bosque templado va por rodales casi
// puros; una selva mezcla decenas de especies árbol a árbol.
[[nodiscard]] float canopy_mixing(Biome b) noexcept;

// Variedad de tono entre copas vecinas (1 = bosque templado): en la selva
// cada copa es de otra especie y otro estado de la hoja.
[[nodiscard]] float canopy_variety(Biome b) noexcept;

// Fracción [0, 1] de un claro del mosaico de rodales que ya ha cerrado el
// regenerado. En el bosque templado un claro de vendaval sigue años como
// pradera (0); en la selva la caída de un árbol la tapan en pocos años
// pioneras y brinzales, así que el claro es dosel bajo y denso, no césped.
[[nodiscard]] float gap_regrowth(Biome b) noexcept;

// Fracción [0, 1] del suelo abierto que tapan la landa y el helechal en el
// corazón de sus corros (terrain::shrub_patch), en clima oceánico: tojo, brezo
// y helecho común de las costas atlánticas.
[[nodiscard]] float heath_cover(Biome b) noexcept;

} // namespace terrain
