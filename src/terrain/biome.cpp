#include "terrain/biome.h"

#include "terrain/ecology.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>

namespace terrain {

namespace {

using S = Species;

constexpr float kPi = 3.14159265f;

// Umbrales de la clasificación (Köppen para el calor, UNEP para el agua).
// Sin un mes de media sobre 10 °C no hay árbol (Köppen ET, el mismo límite
// que la ecología usa para el bosque).
constexpr float kTreeWarmC = kTreelineIsothermC;
// Menos de 4 meses sobre 10 °C: estación corta de coníferas (Köppen Dfc/Cfc
// frente a Dfb/Cfb).
constexpr float kBorealMonths = 4.0f;
// Clima tropical: el mes frío no baja de 18 °C (Köppen A).
constexpr float kTropicalColdC = 18.0f;
// Invierno suave (mes frío sobre 3 °C): la sequía es estival y la vegetación
// esclerófila (Köppen Cs frente a BSk/Dsb).
constexpr float kMildWinterC = 3.0f;
// Índice de aridez P/PET (UNEP 1992): árido < 0.2, semiárido < 0.5,
// subhúmedo seco < 0.65. Los cortes de vegetación siguen a Whittaker.
constexpr float kDesertAi = 0.2f;
constexpr float kSteppeAi = 0.4f;       // estepa → bosque abierto (frío)
constexpr float kWoodlandAi = 0.7f;     // bosque abierto → bosque cerrado
constexpr float kMediterraneanAi = 0.75f;
constexpr float kSavannaAi = 0.7f;      // sabana → bosque tropical seco
constexpr float kRainforestAi = 1.5f;   // bosque seco → selva
// Encharcamiento desde el que el suelo es de humedal (turbera, marjal).
constexpr float kWetlandWaterlog = 0.5f;
// Coldness: 8 meses de estación de crecimiento ya es clima templado cálido.
constexpr float kWarmSeasonMonths = 8.0f;
constexpr float kOceanicRangeC = 5.0f;
constexpr float kContinentalRangeC = 30.0f;
// Suelo desnudo: el déficit hídrico 1 − ET/PET abre la cubierta entre el
// subhúmedo y el semiárido; el dosel la cierra; nunca más del 90 %.
constexpr float kDroughtBareLo = 0.35f;
constexpr float kDroughtBareHi = 0.75f;
constexpr float kCanopyShade = 0.6f;
constexpr float kMaxBare = 0.9f;
// Sucesión primaria: el dosel empieza a cerrarse a la décima parte del
// tiempo característico del bioma y lo completa en él (escala logarítmica:
// líquenes y musgos en décadas, matorral en siglos, bosque en milenios).
constexpr float kSuccessionStartFrac = 0.1f;

float smooth01(float e0, float e1, float x) noexcept {
    const float t = glm::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Especies por bioma. Afinidades: ribera, umbría, frío (dentro del piso),
// suelo pedregoso, continentalidad, costa ventosa, orilla y claro. Ejemplos: el abeto/pícea domina la
// taiga continental y la umbría; el pino silvestre, la oceánica y la solana;
// el roble, el piso cálido del bosque templado; el álamo y el sauce, la
// ribera de cualquier clima seco.
constexpr SpeciesWeight kTundraSpecies[] = {
    {S::ConiferSpruce, 0.4f, 0.0f, 0.2f, 0.0f, 0.0f, 0.8f},
    {S::ConiferPine, 0.4f, 0.0f, -0.2f, 0.0f, 0.0f, -0.8f},
    {S::BroadleafBirch, 0.3f, 0.4f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::DeadSnag, 0.05f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::AtlanticHeather, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, -0.8f},
    {S::AtlanticReed, 1.0f},
};
constexpr SpeciesWeight kBorealSpecies[] = {
    {S::ConiferPine, 0.6f, 0.0f, -0.3f, 0.0f, 0.2f, -0.6f},
    {S::ConiferSpruce, 0.35f, 0.0f, 0.4f, 0.0f, 0.0f, 1.2f},
    {S::BroadleafBirch, 0.15f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::DeadSnag, 0.02f, 0.0f, 0.0f, 0.06f, 0.0f, 0.0f},
    {S::AtlanticWindpine, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.5f},
    {S::AtlanticHeather, 0.7f, 0.0f, -0.2f, 0.3f, 0.3f, -1.0f, 0.6f, 0.0f, 0.5f},
    {S::AtlanticBracken, 0.5f, 0.0f, 0.2f, -0.5f, -0.3f, -0.5f},
    {S::AtlanticGorse, 0.1f, 0.0f, -0.1f, -0.4f, 0.0f, -0.4f, 1.0f, 0.0f, 0.2f},
    {S::AtlanticDeadfall, 1.0f},
    {S::AtlanticReed, 1.0f},
    {S::AtlanticMarram, 1.0f},
    {S::AtlanticDriftwood, 0.06f},
};
constexpr SpeciesWeight kTemperateSpecies[] = {
    {S::BroadleafOak, 0.75f, 0.0f, -0.1f, -0.6f, 0.0f, 0.0f},
    {S::ConiferPine, 0.25f, 0.0f, -0.2f, 1.2f, 0.3f, -0.2f},
    {S::BroadleafBirch, 0.08f, 0.0f, 0.1f, 0.4f, 0.0f, 0.0f},
    {S::ConiferSpruce, 0.0f, 0.0f, 0.2f, 0.3f, 0.0f, 0.6f},
    {S::BroadleafCottonwood, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::AtlanticWillow, 0.0f, 0.8f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.5f},
    {S::AtlanticBeech, 0.40f, 0.0f, 0.4f, -0.2f, 0.0f, -0.4f, -0.6f},
    // Costa expuesta: solo resiste el pino abanderado.
    {S::AtlanticWindpine, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f},
    // Sotobosque: helecho y avellano a la sombra, landa de tojo y brezo en
    // lo abierto y en la costa.
    {S::AtlanticBracken, 1.0f, 0.0f, 0.3f, 0.0f, -0.3f, 0.0f, -0.6f, 0.0f, -0.2f},
    {S::AtlanticHazel, 0.35f, 0.2f, 0.1f, -0.3f, 0.0f, 0.0f, -0.4f, 0.3f},
    {S::AtlanticGorse, 0.05f, 0.0f, -0.2f, -0.2f, 0.2f, -0.6f, 1.6f, -0.3f, 0.7f},
    {S::AtlanticHeather, 0.05f, 0.0f, -0.1f, 0.4f, 0.4f, -0.8f, 1.0f, -0.3f, 0.6f},
    {S::AtlanticDeadfall, 1.0f},
    {S::AtlanticReed, 1.0f},
    {S::AtlanticMarram, 1.0f},
    {S::AtlanticDriftwood, 0.06f},
};
constexpr SpeciesWeight kSteppeSpecies[] = {
    {S::Juniper, 0.5f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f},
    {S::ConiferPine, 0.15f, 0.0f, 0.2f, 0.4f, 0.0f, 0.0f},
    {S::BroadleafCottonwood, 0.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::ShrubSage, 1.0f, 0.0f, 0.0f, 0.0f, -0.5f, 0.0f},
    {S::Boulder, 0.05f, 0.0f, 0.0f, 0.0f, 0.4f, 0.0f},
};
constexpr SpeciesWeight kMediterraneanSpecies[] = {
    {S::BroadleafOak, 1.0f, 0.0f, 0.3f, 0.0f, 0.0f, 0.0f},
    {S::ConiferPine, 0.5f, 0.0f, -0.3f, 0.0f, 0.2f, 0.0f},
    {S::Juniper, 0.3f, 0.0f, 0.0f, 0.0f, 0.6f, 0.0f},
    {S::BroadleafCottonwood, 0.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::ShrubSage, 1.0f, 0.0f, -0.2f, 0.0f, 0.0f, 0.0f},
    {S::TropicalUnderstory, 0.4f, 0.0f, 0.4f, 0.0f, 0.0f, 0.0f},
    {S::AtlanticReed, 1.0f},
    {S::AtlanticMarram, 1.0f},
    {S::AtlanticDriftwood, 0.05f},
};
constexpr SpeciesWeight kWoodlandSpecies[] = {
    {S::Juniper, 1.0f, 0.0f, -0.2f, 0.0f, 0.6f, 0.0f},
    {S::ConiferPine, 0.7f, 0.0f, 0.3f, 0.6f, 0.0f, 0.0f},
    {S::DeadSnag, 0.04f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::BroadleafCottonwood, 0.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::ShrubSage, 1.0f, 0.0f, 0.0f, 0.0f, -0.3f, 0.0f},
    {S::Boulder, 0.04f, 0.0f, 0.0f, 0.0f, 0.4f, 0.0f},
};
constexpr SpeciesWeight kDesertSpecies[] = {
    {S::CactusSaguaro, 0.6f, 0.0f, 0.0f, -1.5f, 0.3f, -0.6f},
    {S::Juniper, 0.3f, 0.0f, 0.0f, 0.8f, 0.4f, 0.0f},
    {S::BroadleafCottonwood, 0.0f, 3.0f, 0.0f, 0.4f, 0.0f, 0.0f},
    {S::Palm, 0.0f, 1.5f, 0.0f, -2.0f, 0.0f, 0.0f},
    {S::ShrubSage, 1.0f, 0.0f, 0.0f, 0.0f, -0.3f, 0.0f},
    {S::Boulder, 0.25f, 0.0f, 0.0f, 0.0f, 0.6f, 0.0f},
};
constexpr SpeciesWeight kSavannaSpecies[] = {
    {S::BroadleafOak, 0.6f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalKapok, 0.3f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::Palm, 0.2f, 1.5f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalUnderstory, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::ShrubSage, 0.5f, 0.0f, -0.3f, 0.0f, 0.3f, 0.0f},
};
constexpr SpeciesWeight kTropicalDrySpecies[] = {
    {S::BroadleafOak, 0.6f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalKapok, 0.5f, 0.0f, 0.2f, 0.0f, 0.0f, 0.0f},
    {S::Palm, 0.2f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::CactusSaguaro, 0.1f, 0.0f, -0.2f, 0.0f, 0.5f, 0.0f},
    {S::TropicalUnderstory, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalBamboo, 0.05f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f},
    {S::TropicalLiana, 1.0f},
    {S::TropicalDeadfall, 1.0f},
};
// Dosel de selva: lo cierran los árboles de dosel; las ceibas emergentes
// asoman sueltas por encima y las palmas se agrupan en la ribera. Sin árboles
// en flor (Rodrigo 2026-12-08: las copas de colores no convencen); el ipé
// sigue en el kit.
constexpr SpeciesWeight kRainforestSpecies[] = {
    {S::TropicalCanopy, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalKapok, 0.07f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalStrangler, 0.14f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::BroadleafOak, 0.20f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalWalkingPalm, 0.20f, 0.2f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::Palm, 0.15f, 0.7f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalAcai, 0.03f, 1.2f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f},
    {S::TropicalBamboo, 0.0f, 0.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.8f, 0.7f},
    // Suelo: a la sombra, aroideas y helechos; la heliconia pide la luz de
    // un claro o de la orilla.
    {S::TropicalUnderstory, 0.8f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalFern, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalAroid, 1.8f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -0.6f},
    {S::TropicalTreefern, 0.35f, 0.3f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::TropicalHeliconia, 0.45f, 0.3f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.5f, 2.5f},
    {S::TropicalLiana, 1.0f},
    {S::TropicalDeadfall, 1.0f},
    {S::TropicalWaterlily, 1.0f},
};
constexpr SpeciesWeight kWetlandSpecies[] = {
    {S::BroadleafCottonwood, 0.6f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::BroadleafBirch, 0.6f, 0.0f, 0.0f, 0.6f, 0.0f, 0.0f},
    {S::DeadSnag, 0.2f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f},
    {S::AtlanticWillow, 0.6f, 0.3f, 0.0f, -0.4f, 0.0f, 0.0f},
    {S::AtlanticHeather, 0.5f, 0.0f, 0.0f, 0.6f, 0.0f, 0.0f},
    {S::AtlanticBracken, 0.3f},
    {S::AtlanticReed, 1.0f},
};

// Suelo de bosque y hojarasca de la isla (los de la paleta original: el clima
// de la isla cae en el bosque templado y el boreal).
constexpr glm::vec3 kAtlanticFloor{0.24f, 0.45f, 0.20f};
constexpr glm::vec3 kLeafLitter{0.36f, 0.29f, 0.19f};

// Tabla de biomas. Columnas: nombre, leyenda, dosel máx., dosel de galería,
// densidad de árboles, de matas leñosas, cobertura herbácea, suelo desnudo,
// apertura por sequía, sucesión (años), hierba, suelo bajo dosel, hojarasca.
const std::array<BiomeTraits, kBiomeCount> kBiomes{{
    {"tundra", {0.62f, 0.74f, 0.78f}, 0.25f, 0.5f, 0.5f, 0.08f, 0.9f, 0.0f, 0.3f, 4000.0f,
     {0.44f, 0.59f, 0.29f}, {0.30f, 0.42f, 0.24f}, {0.40f, 0.36f, 0.26f}, kTundraSpecies},
    {"boreal", {0.10f, 0.36f, 0.30f}, 1.0f, 1.0f, 1.0f, 0.10f, 1.0f, 0.0f, 0.0f, 2500.0f,
     kAtlanticGrass, {0.22f, 0.42f, 0.20f}, {0.33f, 0.28f, 0.20f}, kBorealSpecies},
    {"bosque templado", {0.25f, 0.62f, 0.20f}, 1.0f, 1.0f, 1.0f, 0.10f, 1.0f, 0.0f, 0.0f,
     1500.0f, kAtlanticGrass, kAtlanticFloor, kLeafLitter, kTemperateSpecies},
    {"estepa", {0.86f, 0.80f, 0.45f}, 0.06f, 0.7f, 0.35f, 0.14f, 0.6f, 0.45f, 0.8f, 3000.0f,
     {0.66f, 0.60f, 0.36f}, {0.50f, 0.48f, 0.30f}, {0.45f, 0.38f, 0.26f}, kSteppeSpecies},
    {"mediterraneo", {0.62f, 0.62f, 0.25f}, 0.35f, 0.8f, 0.7f, 0.10f, 0.55f, 0.30f, 0.6f,
     2000.0f, {0.58f, 0.58f, 0.34f}, {0.36f, 0.40f, 0.24f}, {0.42f, 0.34f, 0.24f},
     kMediterraneanSpecies},
    {"sabinar y pinar abierto", {0.55f, 0.50f, 0.30f}, 0.30f, 0.7f, 0.8f, 0.12f, 0.5f, 0.40f,
     0.7f, 5000.0f, {0.60f, 0.58f, 0.36f}, {0.42f, 0.42f, 0.28f}, {0.40f, 0.35f, 0.25f},
     kWoodlandSpecies},
    {"desierto", {0.93f, 0.62f, 0.38f}, 0.03f, 0.6f, 0.25f, 0.025f, 0.15f, 0.85f, 0.3f,
     8000.0f, {0.72f, 0.64f, 0.44f}, {0.62f, 0.56f, 0.40f}, {0.60f, 0.50f, 0.35f},
     kDesertSpecies},
    {"sabana", {0.80f, 0.70f, 0.10f}, 0.25f, 0.8f, 0.35f, 0.03f, 0.9f, 0.25f, 0.5f, 800.0f,
     {0.70f, 0.62f, 0.34f}, {0.55f, 0.52f, 0.30f}, {0.50f, 0.42f, 0.28f}, kSavannaSpecies},
    {"bosque tropical seco", {0.55f, 0.75f, 0.15f}, 0.75f, 1.0f, 0.9f, 0.05f, 0.5f, 0.10f,
     0.5f, 800.0f, {0.55f, 0.58f, 0.30f}, {0.38f, 0.42f, 0.22f}, {0.48f, 0.38f, 0.24f},
     kTropicalDrySpecies},
    {"selva", {0.02f, 0.40f, 0.12f}, 1.0f, 1.0f, 1.3f, 0.75f, 0.12f, 0.0f, 0.1f, 80.0f,
     {0.20f, 0.27f, 0.12f}, {0.17f, 0.19f, 0.10f}, {0.30f, 0.24f, 0.15f}, kRainforestSpecies},
    {"humedal", {0.30f, 0.60f, 0.85f}, 1.0f, 0.6f, 0.5f, 0.03f, 1.0f, 0.0f, 0.0f, 300.0f,
     {0.43f, 0.56f, 0.29f}, {0.32f, 0.40f, 0.22f}, {0.36f, 0.32f, 0.22f}, kWetlandSpecies},
}};

const std::array<SpeciesInfo, kSpeciesCount> kSpecies{{
    {"conifer_spruce", GrowthForm::Tree},
    {"conifer_pine", GrowthForm::Tree},
    {"broadleaf_oak", GrowthForm::Tree},
    {"broadleaf_birch", GrowthForm::Tree},
    {"broadleaf_cottonwood", GrowthForm::Tree},
    {"juniper", GrowthForm::Tree},
    {"shrub_sage", GrowthForm::Shrub},
    {"cactus_saguaro", GrowthForm::Tree},
    {"palm", GrowthForm::Tree},
    {"tropical_kapok", GrowthForm::Tree},
    {"tropical_understory", GrowthForm::Shrub},
    {"tropical_fern", GrowthForm::Shrub},
    {"tropical_canopy", GrowthForm::Tree},
    {"tropical_ipe", GrowthForm::Tree},
    {"dead_snag", GrowthForm::Tree},
    {"boulder", GrowthForm::Shrub},
    {"tropical_liana", GrowthForm::Climber},
    {"tropical_strangler", GrowthForm::Tree},
    {"tropical_acai", GrowthForm::Tree},
    {"tropical_walking_palm", GrowthForm::Tree},
    {"tropical_treefern", GrowthForm::Shrub},
    {"tropical_heliconia", GrowthForm::Shrub},
    {"tropical_aroid", GrowthForm::Shrub},
    {"tropical_bamboo", GrowthForm::Tree},
    {"tropical_deadfall", GrowthForm::Deadwood},
    {"tropical_waterlily", GrowthForm::Floating},
    {"atlantic_windpine", GrowthForm::Tree},
    {"atlantic_beech", GrowthForm::Tree},
    {"atlantic_willow", GrowthForm::Tree},
    {"atlantic_hazel", GrowthForm::Shrub},
    {"atlantic_gorse", GrowthForm::Shrub},
    {"atlantic_heather", GrowthForm::Shrub},
    {"atlantic_bracken", GrowthForm::Shrub},
    {"atlantic_marram", GrowthForm::Strand},
    {"atlantic_reed", GrowthForm::Emergent},
    {"atlantic_driftwood", GrowthForm::Strand},
    {"atlantic_deadfall", GrowthForm::Deadwood},
}};

Biome tropical_biome(float ai) noexcept {
    if (ai < kSavannaAi) {
        return Biome::Savanna;
    }
    return ai < kRainforestAi ? Biome::TropicalDry : Biome::Rainforest;
}

Biome temperate_biome(float ai, float cold_month_c) noexcept {
    if (cold_month_c >= kMildWinterC) {
        return ai < kMediterraneanAi ? Biome::Mediterranean : Biome::TemperateForest;
    }
    if (ai < kSteppeAi) {
        return Biome::Steppe;
    }
    return ai < kWoodlandAi ? Biome::Woodland : Biome::TemperateForest;
}

float succession(float surface_age_yr, float succession_yr) noexcept {
    const float age = std::max(surface_age_yr, 1.0f);
    const float full = std::log10(std::max(succession_yr, 1.0f));
    const float start = std::log10(std::max(succession_yr * kSuccessionStartFrac, 1.0f));
    return smooth01(start, full, std::log10(age));
}

} // namespace

const SpeciesInfo& species_info(Species s) noexcept {
    return kSpecies[static_cast<std::size_t>(s)];
}

std::optional<Species> parse_species(std::string_view name) noexcept {
    for (std::size_t k = 0; k < kSpeciesCount; ++k) {
        if (kSpecies[k].name == name) {
            return static_cast<Species>(k);
        }
    }
    return std::nullopt;
}

const BiomeTraits& biome_traits(Biome b) noexcept {
    return kBiomes[static_cast<std::size_t>(b)];
}

BiomeClimate biome_climate_from_mean(float mean_annual_c, float precip_mm,
                                     float annual_range_c) noexcept {
    BiomeClimate c;
    c.warm_month_c = mean_annual_c + 0.5f * annual_range_c;
    c.annual_range_c = annual_range_c;
    c.precip_mm = precip_mm;
    c.pet_mm = thornthwaite_pet_mm(c.warm_month_c, annual_range_c);
    return c;
}

float growing_months(float warm_month_c, float annual_range_c) noexcept {
    const float amp = 0.5f * std::max(annual_range_c, 0.0f);
    const float mean = warm_month_c - amp;
    if (amp < 1e-3f) {
        return mean > kTreeWarmC ? 12.0f : 0.0f;
    }
    const float x = (kTreeWarmC - mean) / amp;
    if (x >= 1.0f) {
        return 0.0f;
    }
    if (x <= -1.0f) {
        return 12.0f;
    }
    return 12.0f / kPi * std::acos(x);
}

float aridity_index(const BiomeClimate& c) noexcept {
    return c.pet_mm > 0.0f ? c.precip_mm / c.pet_mm : 10.0f;
}

Biome classify_biome(const BiomeClimate& c) noexcept {
    if (c.warm_month_c < kTreeWarmC) {
        return Biome::Tundra;
    }
    const float ai = aridity_index(c);
    if (ai < kDesertAi) {
        return Biome::Desert;
    }
    const float cold_month = c.warm_month_c - c.annual_range_c;
    if (cold_month >= kTropicalColdC) {
        return tropical_biome(ai);
    }
    if (growing_months(c.warm_month_c, c.annual_range_c) < kBorealMonths) {
        if (ai < kSteppeAi) {
            return Biome::Steppe;
        }
        return ai < kWoodlandAi ? Biome::Woodland : Biome::Boreal;
    }
    return temperate_biome(ai, cold_month);
}

Biome classify_site(const BiomeClimate& c, float waterlog) noexcept {
    return waterlog >= kWetlandWaterlog ? Biome::Wetland : classify_biome(c);
}

float niche_cold(float warm_month_c, float annual_range_c) noexcept {
    return 1.0f - smooth01(0.0f, kWarmSeasonMonths, growing_months(warm_month_c, annual_range_c));
}

float niche_continental(float annual_range_c) noexcept {
    return glm::clamp((annual_range_c - kOceanicRangeC) / (kContinentalRangeC - kOceanicRangeC),
                      0.0f, 1.0f);
}

std::array<float, kSpeciesCount> species_weights(Biome b, GrowthForm form,
                                                 const Niche& niche) noexcept {
    std::array<float, kSpeciesCount> w{};
    for (const SpeciesWeight& s : biome_traits(b).species) {
        if (species_info(s.species).form != form) {
            continue;
        }
        const float v = s.base + s.riparian * niche.riparian + s.shade * niche.shade
                      + s.cold * (niche.cold - 0.5f) + s.rocky * niche.rocky
                      + s.continental * (niche.continental - 0.5f) + s.coast * niche.coast
                      + s.bank * niche.bank + s.gap * niche.gap;
        w[static_cast<std::size_t>(s.species)] = std::max(v, 0.0f);
    }
    return w;
}

std::optional<Species> pick_species(Biome b, GrowthForm form, const Niche& niche,
                                    float u) noexcept {
    const std::array<float, kSpeciesCount> w = species_weights(b, form, niche);
    float total = 0.0f;
    for (const float v : w) {
        total += v;
    }
    if (total <= 0.0f) {
        return std::nullopt;
    }
    // Recorrido en el orden de la tabla del bioma: especies vecinas en la
    // tabla comparten los bordes de rodal.
    const float target = glm::clamp(u, 0.0f, 0.9999f) * total;
    float acc = 0.0f;
    std::optional<Species> last;
    for (const SpeciesWeight& s : biome_traits(b).species) {
        const float v = w[static_cast<std::size_t>(s.species)];
        if (v <= 0.0f || species_info(s.species).form != form) {
            continue;
        }
        acc += v;
        last = s.species;
        if (target < acc) {
            return s.species;
        }
    }
    return last;
}

float canopy_cap(Biome b, float riparian, float surface_age_yr) noexcept {
    const BiomeTraits& t = biome_traits(b);
    const float cap = std::max(t.canopy_max, glm::clamp(riparian, 0.0f, 1.0f) * t.riparian_canopy);
    return cap * succession(surface_age_yr, t.succession_yr);
}

float bare_soil_fraction(const GroundLook& look, float dryness, float surface_age_yr,
                         float canopy) noexcept {
    const float drought = smooth01(kDroughtBareLo, kDroughtBareHi, dryness);
    const float climatic = look.bare_soil + (1.0f - look.bare_soil) * look.drought_bare * drought;
    const float pioneer = 1.0f - succession(surface_age_yr, look.succession_yr);
    const float bare = std::max(climatic, pioneer)
                     * (1.0f - kCanopyShade * glm::clamp(canopy, 0.0f, 1.0f));
    return std::min(bare, kMaxBare);
}

float cover_succession(Biome b, float surface_age_yr, float stage_frac) noexcept {
    return succession(surface_age_yr, biome_traits(b).succession_yr * stage_frac);
}

float canopy_mixing(Biome b) noexcept {
    switch (b) {
        case Biome::Rainforest: return 0.75f;
        case Biome::TropicalDry: return 0.4f;
        default: return 0.0f;
    }
}

float canopy_variety(Biome b) noexcept {
    switch (b) {
        case Biome::Rainforest: return 1.7f;
        case Biome::TropicalDry: return 1.6f;
        default: return 1.0f;
    }
}

float gap_regrowth(Biome b) noexcept {
    switch (b) {
        case Biome::Rainforest: return 0.85f;
        case Biome::TropicalDry: return 0.4f;
        default: return 0.0f;
    }
}

float heath_cover(Biome b) noexcept {
    switch (b) {
        case Biome::Tundra: return 0.70f;
        case Biome::Boreal: return 0.70f;
        case Biome::TemperateForest: return 0.60f;
        case Biome::Wetland: return 0.30f;
        default: return 0.0f;
    }
}

float scrub_cover(Biome b) noexcept {
    switch (b) {
        case Biome::Steppe: return 0.32f;
        case Biome::Woodland: return 0.34f;
        case Biome::Desert: return 0.10f;
        default: return 0.0f;
    }
}

GroundLook ground_look(Biome b) noexcept {
    const BiomeTraits& t = biome_traits(b);
    return {t.grass_color, t.floor_color, t.litter_color, t.bare_soil,
            t.drought_bare, t.grass_cover, t.succession_yr, gap_regrowth(b), heath_cover(b),
            scrub_cover(b)};
}

} // namespace terrain
