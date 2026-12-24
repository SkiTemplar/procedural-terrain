#include "terrain/palette.h"

#include "terrain/biome_field.h"
#include "terrain/ecology.h"
#include "terrain/regolith_palette.h"
#include "terrain/stand.h"
#include "terrain/value_noise.h"
#include "terrain/world_recipe.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace terrain {

namespace {

// Anclas RELATIVAS de los gradientes: se escalan con la línea de nieve y la
// cumbre reales de cada mundo (con la config por defecto reproducen las
// cotas de la primera pasada: roca ~210→840, nieve ~840→1230).
constexpr float kRockLowFrac = 0.25f;   // la roca arranca al 25% de la línea de nieve
constexpr float kSnowWhiteFrac = 0.70f; // blanco puro al 70% del snow_line→cumbre
constexpr float kSeaDepthRange = 25.0f;   // m de calado que saturan el oscurecido marino
constexpr float kFreshDepthRange = 10.0f; // m de calado para lechos de lago/río
constexpr float kFreshDepthShade = 0.55f; // valor que pierde el lecho a ese calado
// tanβ (~31-48°) entre los que el lecho deja de retener sedimento.
constexpr float kBedRockTanLo = 0.60f;
constexpr float kBedRockTanHi = 1.10f;
constexpr float kShoreRockBand = 8.0f;    // m sobre el mar: roca lamida, gris fregado
constexpr float kSnowTintKeep = 0.35f;    // fracción del moteado que conserva la nieve
constexpr glm::vec3 kScreeFresh{0.66f, 0.64f, 0.60f}; // fractura fresca de canchal
constexpr float kScreeFreshMix = 0.35f;
constexpr float kScreeBrighten = 1.05f;
// Cubierta de landa vista de lejos: helecho con tojo, y brezo.
constexpr glm::vec3 kBrackenGround{0.40f, 0.44f, 0.18f};
constexpr glm::vec3 kHeatherGround{0.43f, 0.31f, 0.31f};
constexpr glm::vec3 kBankSilt{0.47f, 0.45f, 0.33f};  // limo de ribera húmedo
constexpr glm::vec3 kWetGravel{0.34f, 0.33f, 0.29f}; // grava de cauce mojada
// Lecho de limo y arcilla de una llanura aluvial vieja (orilla de corte,
// cicatriz de meandro): oscuro, no la grava clara de un río de monte.
constexpr glm::vec3 kAlluvialMud{0.29f, 0.25f, 0.17f};
constexpr float kSnowBelowM = 280.0f;   // m bajo la línea de nieve con neveros
constexpr float kSnowSunShiftM = 110.0f; // m que la solana sube la nieve
constexpr float kSnowHeatM = 1.0f / kLapseRateCPerM; // m que sube la nieve por °C de calor del suelo
constexpr float kSnowDriftM = 70.0f;     // m de ondulación del límite por ventisqueros
constexpr float kSnowReliefFrac = 0.66f; // fracción del relieve que ancla los neveros
constexpr float kSnowHollowM = 90.0f;  // m que un canal baja la nieve (una arista la sube)
// Lo más que la redistribución y la umbría suben la cota efectiva (y 1 m).
constexpr float kSnowMaxLiftM = kSnowSunShiftM + kSnowDriftM + kSnowHollowM + 1.0f;
constexpr float kSnowShedTanLo = 1.00f; // tanβ (45°): la nieve empieza a purgar
constexpr float kSnowShedTanHi = 1.40f; // tanβ (~54°): pared sin nieve
constexpr float kSummitShedTanLo = 1.60f; // tanβ (~58°) en la cumbre: hielo y escarcha
constexpr float kSummitShedTanHi = 2.40f; // tanβ (~67°) en la cumbre
constexpr float kSummitShedRampFrac = 0.35f; // fracción de snow_span_ hasta el límite de cumbre
constexpr float kSnowReliefM = 36.0f;    // escala del relieve que purga o retiene la nieve
constexpr float kSnowCoverStepM = 5.0f; // paso del núcleo que suaviza las celdas de nieve
constexpr float kReliefSlopeM = 6.0f;  // semipaso de la pendiente a escala fija
constexpr float kReliefCurvM = 30.0f;  // radio del anillo de concavidad
constexpr float kConcavityFull = 0.08f; // concavidad que satura canal/arista
constexpr float kReliefMinFrac = 0.6f;  // cota (× límite del bosque) desde la que se mide
constexpr float kWetSandBandM = 0.9f; // m sobre el mar que moja el lavado de ola
constexpr float kBankProbeM = 9.0f;   // paso de la sonda de lámina dulce de la ribera
// Franja mojada de una ribera dulce: la capilaridad de la arena y el vaivén
// de la lámina empapan el suelo hasta esta altura sobre el agua.
constexpr float kWetBankM = 0.8f;
constexpr glm::vec3 kWetSoilTint{0.66f, 0.62f, 0.56f}; // el suelo mojado oscurece
constexpr float kWetProbeMinBare = 0.05f; // suelo desnudo desde el que se sondea el agua
// Sombreado del suelo desnudo: el regolito suelto es algo más oscuro que la
// roca fresca de la que sale.
constexpr float kBareSoilShade = 0.92f;
// Roca volcánica (mundo volcán): colada y escoria frescas frente a
// meteorizadas, con la edad de superficie que da la historia eruptiva.
constexpr glm::vec3 kFreshLava{0.14f, 0.135f, 0.13f};
constexpr glm::vec3 kWeatheredLava{0.35f, 0.32f, 0.28f};
constexpr glm::vec3 kFreshScoria{0.26f, 0.24f, 0.23f};
constexpr glm::vec3 kWeatheredScoria{0.38f, 0.34f, 0.30f};
constexpr float kFreshLavaYr = 30.0f;
constexpr float kWeatheredLavaYr = 20000.0f;
constexpr float kAncientSurfaceYr = 1.0e9f;
// Gneis del zócalo: gris de la roca sana y gris pardo de la zona de fractura.
constexpr glm::vec3 kGneissSound{0.29f, 0.295f, 0.31f};
constexpr glm::vec3 kGneissFractured{0.38f, 0.375f, 0.365f};
constexpr glm::vec3 kBasaltScree{0.25f, 0.24f, 0.23f};  // el basalto parte en oscuro
constexpr glm::vec3 kGneissScree{0.58f, 0.585f, 0.59f}; // fractura fresca, sin pátina
// Liquen sobre roca silícea en clima húmedo: costra gris verdosa, sin el ocre
// de las calizas secas.
constexpr glm::vec3 kSiliceousLichen{0.40f, 0.43f, 0.34f};
// Regueros de escorrentía (cianobacterias) en las paredes que chorrean:
// franjas negras verticales de ~10 m.
constexpr float kSeepStain = 0.32f;
// Una superficie más joven que esto no sostiene césped alpino: no hay suelo.
constexpr float kTurfSoilLoYr = 1800.0f;
constexpr float kTurfSoilHiYr = 7500.0f;
constexpr float kDesertVarnish = 0.62f; // oscurecido del barniz del reg respecto a la arena
constexpr float kDesertDust = 0.55f;    // fracción de arena/barniz sobre el canto gris

// Paja: gramínea agostada, la misma en el suelo y en la brizna.
constexpr glm::vec3 kStraw{0.62f, 0.55f, 0.31f};
// Matorral seco (artemisa, sabina rastrera) visto como cubierta: hoja gris
// verdosa y la sombra que guarda debajo.
constexpr glm::vec3 kScrubGround{0.27f, 0.28f, 0.19f};
constexpr float kScrubMaxCover = 0.70f;
// Suelo desnudo del bioma entre el que la hierba pasa de verde a la suya.
constexpr float kAridBareLo = 0.05f;
constexpr float kAridBareHi = 0.35f;
// Déficit hídrico que agosta la hierba (el de las calvas de la pradera).
constexpr float kStrawDeficitLo = 0.12f;
constexpr float kStrawDeficitHi = 0.35f;

// La superficie expuesta de una capa es algo más oscura que su roca fresca.
constexpr float kExposedStratum = 0.90f;

// Meteorización de la roca sin capas simuladas: manchas irregulares de tres
// tamaños (~230, 70 y 22 m) en [-1, 1], sin ninguna función periódica de la
// cota. Un seno de la altura, por mucho que cambie de fase, dibuja anillos
// paralelos en la ladera; las capas solo se pintan donde el LEM las tiene.
float weathering_mottle(float wx, float wz, float seed) {
    const float broad = value_noise(wx * 0.0043f + seed, wz * 0.0043f - seed);
    const float mid = value_noise((wx + 0.6f * wz) * 0.0122f - seed, (wz - 0.6f * wx) * 0.0122f);
    const float fine = value_noise(wx * 0.045f, wz * 0.045f + seed);
    return 2.0f * (0.50f * broad + 0.32f * mid + 0.18f * fine) - 1.0f;
}

// Foliación del gneis: bandas claras (cuarzo y feldespato) y oscuras (biotita
// y anfíbol) de decenas de metros, casi verticales y con un rumbo que gira
// por macizos (~1.5 km). En una pared se leen como franjas que bajan, no como
// curvas de nivel.
float gneiss_foliation(float y, float wx, float wz) {
    const float strike =
        6.2831853f * value_noise(wx * 0.0007f - 11.0f, wz * 0.0007f + 6.0f);
    const float across = wx * std::cos(strike) + wz * std::sin(strike) + 0.25f * y;
    const float fold =
        40.0f * (value_noise(wx * 0.006f + 9.0f, wz * 0.006f - 2.0f) - 0.5f);
    const float s = (across + fold) * 0.21f;
    return 0.98f + 0.03f * std::sin(s) + 0.02f * std::sin(s * 2.7f + 0.9f);
}

// Tinte de suelo COHERENTE (~3.3 m): el hash por nodo con color flat pintaba
// cada triángulo de un brillo aleatorio distinto — el "tablero de colores
// cuadrados" del feedback. El value noise da manchas continuas entre celdas.
// Variación tonal DENTRO de cada material (feedback 2026-07-08 "color blocky"):
// dos escalas — grano fino (~3 m) + manchas medias (~22 m) — para que el color
// no sea plano por celda. Rango ampliado respecto al 0.94±0.06 anterior.
// El grano fino se queda en ±3 %: en las facetas lejanas (10-40 m) un ruido
// de 3 m equivale a un valor aleatorio por cara y pintaba confeti; el peso de
// la variación pasa a las manchas medias, coherentes entre caras vecinas.
float ground_tint(float wx, float wz) {
    const float fine = value_noise(wx * 0.30f, wz * 0.30f);
    const float coarse = value_noise(wx * 0.045f + 5.0f, wz * 0.045f - 9.0f);
    return 0.90f + 0.06f * fine + 0.14f * coarse;
}

// Mancha coherente de faceta en [-0.5, 0.5] (~90 m y ~30 m): el salto de
// valor entre caras vecinas sale de aquí y no de un hash por cara, así que una
// ladera se lee en parches (suelo, humedad, edad del pasto) y no en confeti.
float facet_patch(float wx, float wz) {
    return 0.62f * value_noise(wx * 0.011f - 31.0f, wz * 0.011f + 17.0f)
         + 0.38f * value_noise(wx * 0.034f + 13.0f, wz * 0.034f - 41.0f) - 0.5f;
}

// Hash entero con avalancha completa (finalizador de murmur3) para el pequeño
// salto residual por cara.
float face_hash01(std::uint32_t h) {
    h ^= h >> 16u;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13u;
    h *= 0xC2B2AE35u;
    h ^= h >> 16u;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

// Decisión por cara (estilo low-poly, iter. 8): una faceta es nieve O roca,
// césped O roca. La mezcla fraccionaria de las coberturas pintaba la cumbre
// entera de un beige gris intermedio, sin separación de materiales. El umbral
// se desplaza con un ruido COHERENTE de ~18 m (±kPickNoise/2) y apenas con el
// hash de la cara: el contacto serpentea en manchas de varias caras. Con un
// salto aleatorio por cara la franja de transición (media ladera, porque la
// cobertura varía despacio) salía en confeti de caras blancas sueltas.
constexpr float kPickNoise = 0.45f;
constexpr float kPickNoiseFreq = 0.055f; // 1/m
// Con el color interpolado entre nodos (estilo suave), una transición de menos
// de un nodo dibuja la rejilla en dientes de sierra: el contacto ocupa varios.
constexpr float kPickJitter = 0.02f;
constexpr float kPickSoft = 0.15f;

// Matiz de la nieve según la cara mire al sol (sunny en [-1, 1]): la solana
// crema cálida, la umbría azulada (la ilumina el cielo, no el sol). Exagera el
// contraste luz/sombra que el sombreado solo dejaba en un gris lavanda.
glm::vec3 snow_aspect_tint(float sunny) {
    return glm::mix(glm::vec3{0.88f, 0.93f, 1.01f}, glm::vec3{1.04f, 1.01f, 0.95f},
                    glm::smoothstep(-0.6f, 0.6f, sunny));
}

// Suelo firme sobre el que la nieve puede quedar retenida.
bool retains_snow(Material m) {
    return m == Material::Grass || m == Material::Forest || m == Material::Rock
        || m == Material::Gravel;
}

bool is_fresh_bed(Material m) {
    return m == Material::LakeBed || m == Material::RiverBed;
}

} // namespace

glm::vec3 material_color(Material m) {
    switch (m) {
        case Material::Seabed: return {0.55f, 0.53f, 0.38f};
        case Material::Sand: return {0.86f, 0.79f, 0.58f};
        case Material::Grass: return {0.42f, 0.62f, 0.28f};
        case Material::Forest: return {0.24f, 0.45f, 0.20f};
        case Material::Rock: return {0.49f, 0.46f, 0.43f};
        case Material::Snow: return {0.93f, 0.94f, 0.96f};
        case Material::RiverBed: return {0.56f, 0.53f, 0.43f};
        case Material::LakeBed: return {0.42f, 0.42f, 0.32f};
        case Material::Gravel: return {0.58f, 0.55f, 0.50f};
        case Material::Marsh: return {0.45f, 0.49f, 0.30f};
    }
    return {1.0f, 0.0f, 1.0f};
}

DryHerb dry_herb(const GroundLook& look, float deficit) noexcept {
    const float straw =
        look.drought_bare * glm::smoothstep(kStrawDeficitLo, kStrawDeficitHi, deficit);
    return {glm::mix(look.grass, kStraw, straw) / kAtlanticGrass,
            glm::smoothstep(kAridBareLo, kAridBareHi, look.bare_soil)};
}

DryHerb Palette::dry_herb_at(float wx, float wz) const {
    return dry_herb(ground_look_at(*data_, wx, wz), dryness_at(wx, wz));
}

Palette::Palette(const TerrainData& data)
    : data_(&data),
      barren_(!recipe_for(data.config.world).has_life),
      sea_level_(data.config.sea_level),
      snow_line_(data.snow_line_m > 0.0f ? data.snow_line_m
                                         : data.config.snow_line_m) {
    heath_climate_ = 1.0f - glm::smoothstep(0.2f, 0.5f, niche_continental(data.config.annual_range_c));
    tree_line_ = std::max(data.treeline_m > 0.0f ? data.treeline_m
                                                 : data.config.treeline_m,
                          1.0f);
    snow_span_ =
        std::max((data.max_height_m - snow_line_) * kSnowWhiteFrac, 50.0f);
    const float az = kSunAzimuthDeg * 3.14159265f / 180.0f;
    const float alt = kSunAltitudeDeg * 3.14159265f / 180.0f;
    sun_ = {std::cos(az) * std::cos(alt), std::sin(alt), std::sin(az) * std::cos(alt)};
    rock_low_ = kRockLowFrac * snow_line_;
    rock_span_ = std::max(snow_line_ - rock_low_, 1.0f);
    // La edad de superficie también la traen mundos sin lava (la llanura
    // aluvial de la selva): la roca volcánica es solo del volcán.
    volcanic_ = data.config.world == WorldKind::Volcano && !data.surface_age_yr.empty();
    crystalline_ = recipe_for(data.config.world).crystalline_basement;
    scree_fresh_ = volcanic_ ? kBasaltScree : (crystalline_ ? kGneissScree : kScreeFresh);
    has_snow_ = !barren_ && (data.max_height_m > snow_line_ - 2.0f * kSnowBelowM
                             || recipe_for(data.config.world).relief_snowfields);
    const auto sand = recipe_for(data.config.world).sand_rgb;
    world_sand_ = {sand[0], sand[1], sand[2]};
    if (recipe_for(data.config.world).graded_rivers) {
        herb_succession_frac_ = kAlluvialHerbFrac;
        alluvial_ = true;
    }
}

// Litología bilineal sobre el grid macro del LEM (mismo patrón que la luz
// precomputada). 0.5 (formación neutra) si el campo no existe.
float Palette::lithology_at(float wx, float wz) const {
    return field_at(data_->lithology, data_->litho_res, wx, wz, 0.5f);
}

// Déficit hídrico del suelo de la ecología física (lluvia × TWI × radiación):
// la hierba se agosta donde falta agua, no donde lo dicta un ruido.
float Palette::dryness_at(float wx, float wz) const {
    return field_at(data_->dryness, data_->precip_res, wx, wz, 0.3f);
}

float Palette::field_at(const std::vector<float>& field, int lr, float wx,
                        float wz, float fallback) const {
    if (lr < 2 || field.size() != static_cast<size_t>(lr) * static_cast<size_t>(lr)) {
        return fallback;
    }
    const float size = data_->height.size();
    const float half = size * 0.5f;
    const float fx = glm::clamp((wx + half) / size * static_cast<float>(lr - 1),
                                0.0f, static_cast<float>(lr - 1));
    const float fz = glm::clamp((wz + half) / size * static_cast<float>(lr - 1),
                                0.0f, static_cast<float>(lr - 1));
    const int x0 = std::min(static_cast<int>(fx), lr - 2);
    const int z0 = std::min(static_cast<int>(fz), lr - 2);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    const auto at = [&](int x, int z) {
        return field[static_cast<size_t>(z) * static_cast<size_t>(lr) + x];
    };
    const float top = std::lerp(at(x0, z0), at(x0 + 1, z0), tx);
    const float bot = std::lerp(at(x0, z0 + 1), at(x0 + 1, z0 + 1), tx);
    return std::lerp(top, bot, tz);
}

float Palette::water_level_near(float wx, float wz) const {
    const auto& hf = data_->height;
    const int res = hf.resolution();
    const float half = hf.size() * 0.5f;
    const float inv_cell = 1.0f / hf.cell_size();
    const int x = std::clamp(
        static_cast<int>(std::round((wx + half) * inv_cell)), 0, res - 1);
    const int z = std::clamp(
        static_cast<int>(std::round((wz + half) * inv_cell)), 0, res - 1);
    return data_->hydrology
        .water_level[static_cast<size_t>(z) * static_cast<size_t>(res)
                     + static_cast<size_t>(x)];
}

// Roca con gradiente de altitud, clima y formación (paleta C4, feedback
// 2026-07-11 "montañas muy uniformes"): la roca baja es parda-cálida
// (meteorización, líquenes, suelo residual); la alta, gris-azulada fría y
// notablemente MÁS OSCURA que la nieve — sin ese contraste las cumbres
// fundían en un blanco uniforme. El matiz cálido↔frío por zonas sale de la
// litología del LEM: formación blanda (sedimentaria) cálida, dura fría.
glm::vec3 Palette::rock_base(float y, float climate, float cx, float cz) const {
    // Serie estratificada: el color es el de la capa que aflora a esa cota,
    // la misma que el LEM erosionó.
    if (!data_->strata.empty()) {
        return strata_color(data_->strata, y, cx, cz, data_->height.size());
    }
    if (volcanic_) {
        return volcanic_rock(cx, cz);
    }
    if (crystalline_) {
        // La roca sana es gris a cualquier cota; las zonas de fractura
        // (litología alta) meteorizan a un gris pardo más claro.
        return glm::mix(kGneissSound, kGneissFractured,
                        glm::smoothstep(0.15f, 0.65f, lithology_at(cx, cz)));
    }
    const float alt_k =
        glm::clamp((y - sea_level_ - rock_low_) / rock_span_, 0.0f, 1.0f);
    // La alta no llega al gris neutro: bajo el ambiente azul del cielo un gris
    // frío se leía violeta y lavado junto al bosque saturado. Iter. 7: menos
    // pardo-rosado (la crítica leía la roca como una banda marrón de cota):
    // gris cálido abajo, gris piedra arriba; el matiz lo pone la formación.
    // Iter. 8: la alta, pizarra fría y más oscura (0.42): junto a la nieve
    // (0.9) la roca se separa en valor y no en un beige intermedio.
    glm::vec3 c = glm::mix(glm::vec3{0.52f, 0.48f, 0.42f},
                           glm::vec3{0.41f, 0.41f, 0.42f}, alt_k);
    // El sector cálido tira a ocre; el frío se queda neutro.
    c = glm::mix(c, glm::vec3{0.56f, 0.50f, 0.40f},
                 0.18f * climate * (1.0f - alt_k));
    // Formación dura gris azulada (cristalina), blanda ocre (sedimentaria):
    // la litología del LEM reparte el matiz de la roca por macizos.
    return c * glm::mix(glm::vec3{0.88f, 0.95f, 1.06f},
                        glm::vec3{1.14f, 1.00f, 0.82f}, lithology_at(cx, cz));
}

// Canchal de montaña: derrubio de la pared de encima, con su mismo matiz de
// formación pero más claro (fractura fresca, sin pátina ni líquenes) y sin el
// bandeado de estratos, que en un montón de bloques no existe.
glm::vec3 Palette::scree(float y, float climate, float cx, float cz) const {
    return glm::mix(rock_base(y, climate, cx, cz), scree_fresh_, kScreeFreshMix)
         * kScreeBrighten;
}

float Palette::surface_age_at(float wx, float wz) const {
    return field_at(data_->surface_age_yr, data_->litho_res, wx, wz, kAncientSurfaceYr);
}

// Roca volcánica por formación y edad (mundo volcán): la colada fresca es
// casi negra (vidrio y costra sin alterar), el piroclasto gris rojizo (ceniza
// gris con escoria oxidada en caliente) y ambos se aclaran hacia un
// pardo grisáceo al meteorizarse en escala logarítmica de edad (décadas a
// decenas de milenios).
glm::vec3 Palette::volcanic_rock(float cx, float cz) const {
    const float age = std::max(surface_age_at(cx, cz), 1.0f);
    const float weathered = glm::clamp(
        std::log10(age / kFreshLavaYr) / std::log10(kWeatheredLavaYr / kFreshLavaYr), 0.0f,
        1.0f);
    const glm::vec3 lava = glm::mix(kFreshLava, kWeatheredLava, weathered);
    const glm::vec3 tephra = glm::mix(kFreshScoria, kWeatheredScoria, weathered);
    return glm::mix(lava, tephra, glm::clamp(lithology_at(cx, cz), 0.0f, 1.0f));
}

// Fracción de una sonda 3×3 (paso kBankProbeM) con lámina de río o lago.
float Palette::fresh_water_fraction(float wx, float wz) const {
    int wet = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const float wl = water_level_near(wx + kBankProbeM * static_cast<float>(dx),
                                              wz + kBankProbeM * static_cast<float>(dz));
            wet += std::isnan(wl) ? 0 : 1;
        }
    }
    return static_cast<float>(wet) / 9.0f;
}

// Suelo empapado junto al agua dulce: 1 a ras de la lámina más alta de la
// sonda, 0 a kWetBankM por encima (o sin agua cerca).
float Palette::wet_fringe(float y, float wx, float wz) const {
    float level = -std::numeric_limits<float>::infinity();
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const float wl = water_level_near(wx + kBankProbeM * static_cast<float>(dx),
                                              wz + kBankProbeM * static_cast<float>(dz));
            if (!std::isnan(wl)) {
                level = std::max(level, wl);
            }
        }
    }
    return 1.0f - glm::clamp((y - level) / kWetBankM, 0.0f, 1.0f);
}

bool Palette::littoral_near(float wx, float wz) const {
    const auto& hf = data_->height;
    const auto& wave = data_->wave_energy;
    if (wave.size() != hf.data().size()) {
        return false;
    }
    const int res = hf.resolution();
    const float half = hf.size() * 0.5f;
    const float inv_cell = 1.0f / hf.cell_size();
    const int x = std::clamp(
        static_cast<int>(std::round((wx + half) * inv_cell)), 0, res - 1);
    const int z = std::clamp(
        static_cast<int>(std::round((wz + half) * inv_cell)), 0, res - 1);
    return wave[static_cast<size_t>(z) * static_cast<size_t>(res)
                + static_cast<size_t>(x)] > 0.0f;
}

glm::vec3 Palette::rock(float y, float climate, float wx, float wz,
                        float cx, float cz) const {
    glm::vec3 c = rock_base(y, climate, cx, cz);
    if (!data_->strata.empty()) {
        // Las capas y sus bancos ya son reales (terrain/strata.h).
        return c * kExposedStratum;
    }
    // Un edificio de coladas y piroclastos no tiene estratos sedimentarios:
    // en el cono, bandas por cota serían anillos de curva de nivel.
    if (volcanic_) {
        return c;
    }
    // Banda de salpicadura: la roca lamida por el oleaje queda gris fregado,
    // sin tinte cálido ni formación — ahí no se deposita nada (misma regla
    // física que el clasificador de orilla), y el dithering roca↔grava de la
    // costa vuelve a ser gris-sobre-gris, no un moteado marrón.
    const float shore_k =
        1.0f - glm::clamp((y - sea_level_) / kShoreRockBand, 0.0f, 1.0f);
    c = glm::mix(c, glm::vec3{0.50f, 0.475f, 0.45f}, shore_k);
    if (crystalline_) {
        return c * gneiss_foliation(y, wx, wz);
    }
    // Óxidos de hierro donde el agua escurre y se seca: manchas pardas tenues
    // sobre el matiz de la formación.
    const float inland = 1.0f - shore_k;
    const float rust = glm::smoothstep(0.05f, 0.55f, weathering_mottle(wx, wz, 31.0f));
    c = glm::mix(c, c * glm::vec3{1.12f, 0.95f, 0.80f}, 0.30f * rust * inland);
    return c * (0.93f + 0.13f * weathering_mottle(wx, wz, 7.0f) * inland);
}

// Nieve con gradiente de cota: sucia y azulada-gris junto al límite (polvo de
// roca, hielo viejo), más limpia hacia la cumbre real de este mundo. Iter. 10:
// albedo máximo 0.90 (antes 0.98): con el sol a 1.15 la nieve al sol saturaba
// en el ACES y las caras de un nevero perdían su lado de luz y de sombra.
glm::vec3 Palette::snow(float y) const {
    const float alt_k = glm::clamp((y - snow_line_) / snow_span_, 0.0f, 1.0f);
    return glm::mix(glm::vec3{0.80f, 0.82f, 0.85f},
                    glm::vec3{0.90f, 0.90f, 0.88f}, alt_k);
}

// Arena de playa cálida (cuarzo con feldespato y conchas): dorada en clima
// frío, más clara en el cálido, nunca el gris casi blanco que satura con el
// sol. La franja que barre el lavado de la ola queda mojada: más oscura y
// algo más saturada.
glm::vec3 Palette::beach_sand(float y, float climate) const {
    // Arena propia del mundo (receta): la de un erg no es la de una playa.
    if (world_sand_.r + world_sand_.g + world_sand_.b > 0.0f) {
        return world_sand_;
    }
    const glm::vec3 dry = glm::mix(glm::vec3{0.84f, 0.69f, 0.45f},
                                   glm::vec3{0.89f, 0.80f, 0.61f}, climate * climate);
    const float wet = 1.0f - glm::clamp((y - sea_level_) / kWetSandBandM, 0.0f, 1.0f);
    return glm::mix(dry, dry * glm::vec3{0.66f, 0.62f, 0.56f}, wet);
}

glm::vec3 Palette::ground(Material m, float forest_density, float climate,
                          float y, float wx, float wz, float cx,
                          float cz) const {
    if (barren_) {
        return barren_ground(*data_, m, wx, wz, y);
    }
    glm::vec3 c;
    if (m == Material::Grass || m == Material::Forest) {
        // Los claros del mosaico de rodales (terrain/stand.h) son pradera
        // también en el suelo, no solo ausencia de árboles. Hierba y suelo
        // de bosque son los del bioma (pradera atlántica, pasto pajizo de
        // estepa, verde de selva), mezclados en el ecotono.
        GroundLook look = ground_look_at(*data_, cx, cz);
        // Sobre aluvión la hierba cierra el suelo mucho antes que el dosel.
        look.succession_yr *= herb_succession_frac_;
        // El claro que el regenerado ya ha cerrado (selva) vuelve a ser
        // suelo de bosque.
        const float stand_density = forest_density
            * (1.0f - stand_gap(cx, cz, forest_density) * (1.0f - look.gap_regrowth));
        c = glm::mix(look.grass, look.floor, stand_density);
        // Landa: donde la siembra pone tojo, brezo y helecho, el suelo abierto
        // toma el color de esa cubierta. Abajo domina el helecho; hacia el
        // límite del bosque, el brezo. Es propia del clima oceánico.
        const float heath = look.heath_cover * heath_climate_ * (1.0f - stand_density)
                          * glm::smoothstep(0.75f, 1.75f, shrub_patch(cx, cz));
        if (heath > 0.0f) {
            const float up = glm::clamp((y - sea_level_) / tree_line_, 0.0f, 1.0f);
            c = glm::mix(c, glm::mix(kBrackenGround, kHeatherGround,
                                     glm::smoothstep(0.35f, 0.85f, up)), heath);
        }
        // Calvas agostadas donde el balance hídrico deja déficit (1 − ET/PET:
        // solanas de cresta, sombra de lluvia); en el clima hiperoceánico la
        // mediana es ~0.05, así que la escala arranca en 0.12. El bosque
        // denso protege: viven en los claros.
        const float deficit = dryness_at(cx, cz);
        const float patch =
            glm::smoothstep(kStrawDeficitLo, kStrawDeficitHi, deficit) * (1.0f - 0.8f * forest_density);
        // La hierba se agosta subiendo hacia el límite del bosque (frío).
        const float alt_dry =
            glm::clamp((y - sea_level_ - 0.30f * tree_line_)
                           / (0.70f * tree_line_),
                       0.0f, 1.0f);
        const float dryness = glm::clamp(
            alt_dry * 0.30f + 0.30f * deficit + 0.55f * patch, 0.0f, 0.85f);
        c = glm::mix(c, kStraw, dryness);
        // Suelo desnudo entre las matas (biome.h): el de la cubierta rala del
        // bioma, el que abre el déficit local y el de una superficie joven
        // que la sucesión aún no ha cubierto. El regolito tiene el color de
        // su roca madre (estratos, colada por edad o la formación del LEM).
        const float bare =
            bare_soil_fraction(look, deficit, surface_age_at(cx, cz), forest_density);
        if (bare > 0.0f) {
            glm::vec3 soil = rock_base(y, climate, cx, cz) * kBareSoilShade;
            if (bare > kWetProbeMinBare) {
                soil = glm::mix(soil, soil * kWetSoilTint, wet_fringe(y, wx, wz));
            }
            c = glm::mix(c, soil, bare);
        }
        // El matorral de los biomas secos va a corros, los mismos de la siembra.
        if (look.scrub_cover > 0.0f) {
            const float scrub = look.scrub_cover * shrub_patch(cx, cz) * (1.0f - stand_density);
            c = glm::mix(c, kScrubGround, std::min(scrub, kScrubMaxCover));
        }
    } else if (m == Material::Sand) {
        // Arena de ribera (limo y arena fina húmedos junto a un cauce): parda
        // y oscura, no la arena lavada de playa que leía como raya blanca.
        // Solo donde hay lámina dulce cerca: la trasplaya abrigada (sin
        // energía de ola en su celda) sigue siendo playa, no un parche de limo
        // en mitad de la arena. La mezcla es continua: sin bordes en sierra.
        const float silt_k = littoral_near(wx, wz)
            ? 0.0f
            : glm::smoothstep(0.0f, 0.45f, fresh_water_fraction(wx, wz));
        c = glm::mix(beach_sand(y, climate), kBankSilt, silt_k);
        if (silt_k > 0.0f) {
            c = glm::mix(c, c * kWetSoilTint, wet_fringe(y, wx, wz));
        }
    } else if (m == Material::Rock) {
        c = rock(y, climate, wx, wz, cx, cz);
    } else if (m == Material::Gravel && !littoral_near(wx, wz)) {
        c = scree(y, climate, cx, cz); // la grava de playa conserva su color
        if (world_sand_.r + world_sand_.g + world_sand_.b > 0.0f) {
            // Pavimento de desierto (reg): cantos con barniz de óxidos y el
            // polvo de la arena del mundo entre ellos, no canchal gris.
            c = glm::mix(c, world_sand_ * kDesertVarnish, kDesertDust);
        }
    } else if (m == Material::RiverBed && littoral_near(wx, wz)) {
        // Boca del río en la playa: el cauce corta arena mojada (delta
        // somero), no la grava oscura de un torrente de montaña.
        c = beach_sand(sea_level_, climate);
    } else if (m == Material::RiverBed && std::isnan(water_level_near(wx, wz))) {
        // Cauce sin lámina resuelta: grava húmeda medio cubierta de hierba y
        // musgo de la orilla; la grava sola dibujaba una pista gris continua
        // por el fondo de los barrancos secos.
        c = glm::mix(kWetGravel, material_color(Material::Grass) * 0.80f, 0.45f);

    } else if (m == Material::Snow) {
        c = snow(y);
    } else if (m == Material::Seabed) {
        // El fondo oscurece con el calado REAL bajo el nivel del mar de la
        // config: da lectura de profundidad a través del alpha del agua.
        const float depth_k =
            glm::clamp((sea_level_ - y) / kSeaDepthRange, 0.0f, 1.0f);
        c = glm::mix(material_color(Material::Seabed),
                     glm::vec3{0.33f, 0.36f, 0.30f}, depth_k);
    } else if (m == Material::LakeBed || m == Material::RiverBed) {
        // Mismo trato que el mar: el lecho dulce oscurece con el calado bajo
        // su lámina local — un lago profundo ya no lee como agua de rodilla.
        c = material_color(m);
        if (alluvial_) {
            // El lecho es del mismo depósito que su orilla: arena de barra
            // donde el cauce está activo o acaba de migrar y limo oscuro donde
            // la superficie es vieja. Con la grava clara, el margen somero de
            // un brazo abandonado se leía como una orla blanca en sierra.
            GroundLook look = ground_look_at(*data_, cx, cz);
            look.succession_yr *= herb_succession_frac_;
            const float young = bare_soil_fraction(look, 0.0f, surface_age_at(cx, cz), 0.0f);
            c = glm::mix(kAlluvialMud, rock_base(y, climate, cx, cz) * kBareSoilShade, young);
        }
        c *= fresh_depth_shade(y, wx, wz);
    } else {
        c = material_color(m);
    }

    float tint = ground_tint(wx, wz);
    if (m == Material::Snow) {
        // El moteado de suelo (±27%) invertía el gradiente de cota de la
        // nieve (±15%) vértice a vértice: la nieve conserva solo una fracción.
        tint = std::lerp(1.0f, tint, kSnowTintKeep);
    }
    return c * tint;
}

// Relieve a escala fija en las facetas cercanas (la normal de una cara de
// 1-2 m es rizado, no ladera): tanβ por diferencias centrales a
// ±kReliefSlopeM y concavidad = (media del anillo a kReliefCurvM − h) /
// kReliefCurvM, > 0 en canal o vaguada y < 0 en cresta o espolón. En facetas
// mayores que la sonda (LOD lejano, iter. 9) la sonda crece con la cara: con
// la sonda fija cada cara de 78 m caía al azar en un lado u otro de un
// barranco más estrecho que ella y la ladera se pintaba en columnas.
Palette::Relief Palette::relief_at(float wx, float wz, float facet_m) const {
    const auto& hf = data_->height;
    const float s = std::max(kReliefSlopeM, 0.5f * facet_m);
    const float gx = (hf.sample(wx + s, wz) - hf.sample(wx - s, wz)) / (2.0f * s);
    const float gz = (hf.sample(wx, wz + s) - hf.sample(wx, wz - s)) / (2.0f * s);
    const float r = std::max(kReliefCurvM, facet_m);
    const float d = r * 0.7071068f;
    const float ring = 0.125f * (hf.sample(wx + r, wz) + hf.sample(wx - r, wz)
                                 + hf.sample(wx, wz + r) + hf.sample(wx, wz - r)
                                 + hf.sample(wx + d, wz + d) + hf.sample(wx - d, wz - d)
                                 + hf.sample(wx + d, wz - d) + hf.sample(wx - d, wz + d));
    return {std::sqrt(gx * gx + gz * gz), (ring - hf.sample(wx, wz)) / r,
            sunny_of(glm::normalize(glm::vec3{-gx, 1.0f, -gz}))};
}

float Palette::sunny_of(glm::vec3 n) const {
    return glm::clamp(glm::dot(n, sun_) / std::max(sun_.y, 0.1f) - 1.0f, -1.0f, 1.0f);
}

float Palette::pick(float k, const FaceCtx& f, std::uint32_t salt) const {
    const float o = static_cast<float>(salt) * 1.37f;
    const float coherent =
        value_noise(f.cx * kPickNoiseFreq + o, f.cz * kPickNoiseFreq - o) - 0.5f;
    const float j = kPickNoise * coherent + kPickJitter * (face_hash01(f.id * 5u + salt) - 0.5f);
    return glm::smoothstep(0.5f - kPickSoft, 0.5f + kPickSoft, k + j);
}

// Ancla: la línea de nieve estacional o, si queda por encima, el último
// cuarto del relieve real (en un mundo de cumbres bajas las caras altas
// en umbría siguen guardando neveros). En un clima árido o en un cono
// aislado sin circos manda solo el clima.
float Palette::snow_anchor() const {
    return (volcanic_ || !recipe_for(data_->config.world).relief_snowfields)
               ? snow_line_
               : std::min(snow_line_,
                          sea_level_ + kSnowReliefFrac * (data_->max_height_m - sea_level_));
}

float Palette::snow_floor() const {
    return snow_anchor() - kSnowBelowM - kSnowMaxLiftM;
}

// Nieve retenida en la cara: cerca y por encima de la línea de nieve, la
// cara tendida y en umbría la conserva (menos radiación que la funda, menos
// pendiente que la purgue); la solana empinada queda en roca. Es la misma
// regla de balance que la ecología aplica a escala de celda, resuelta aquí a
// escala de faceta. Iter. 7: el viento barre crestas y la acumula en canales
// y hoyas (concavidad). Iter. 8: el límite lo deshilacha pick() en manchas
// coherentes, no un salto de cota por cara.
float Palette::snow_cover(const FaceCtx& f) const {
    const float anchor = snow_anchor();
    // Redistribución por el viento: ventisqueros en sotavento y crestas
    // barridas ondulan el límite ±kSnowDriftM a escala de ~400 m; el ruido
    // solo modula la cota efectiva, la regla de balance es la misma.
    const float drift = kSnowDriftM
        * (2.0f * value_noise(f.cx * 0.0025f + 7.0f, f.cz * 0.0025f - 3.0f) - 1.0f);
    const float hollow =
        kSnowHollowM * glm::clamp(f.relief.concavity / kConcavityFull, -1.0f, 1.0f);
    // Orientación y pendiente de la LADERA (relieve a ~12 m), no de la cara:
    // con la normal de una faceta de 1-2 m el rizado fino decidía nieve o
    // roca cara a cara y la cumbre salía en confeti blanco y gris.
    const float heat = kSnowHeatM * field_at(data_->ground_heat_c, data_->litho_res, f.cx, f.cz, 0.0f);
    const float eff_y = f.y - kSnowSunShiftM * f.relief.sunny + drift + hollow - heat;
    const float alt = glm::smoothstep(anchor - kSnowBelowM, anchor + 40.0f, eff_y);
    return alt * (1.0f - snow_shed(f.y, f.relief.tan_slope));
}

// La nieve purga por aludes y sluffs por encima de ~45-54° (tanβ 1.0-1.4)
// junto a la línea de nieve. Hacia la cumbre el frío la convierte en hielo y
// escarcha que se agarran a caras más empinadas: el límite sube hasta
// ~58-67° y las pirámides de cumbre siguen blancas. Antes el corte era fijo en
// 1 − cosβ 0.55-0.85 (63-81°) y las paredes medias salían nevadas.
float Palette::snow_shed(float y, float tan_slope) const {
    // Rampa corta: los picos secundarios, a un tercio del recorrido nieve →
    // cumbre, ya agarran como la cumbre (con la rampa entera quedaban pelados).
    const float alt_k = glm::clamp((y - snow_line_) / (kSummitShedRampFrac * snow_span_),
                                   0.0f, 1.0f);
    const float lo = glm::mix(kSnowShedTanLo, kSummitShedTanLo, alt_k);
    const float hi = glm::mix(kSnowShedTanHi, kSummitShedTanHi, alt_k);
    return glm::smoothstep(lo, hi, tan_slope);
}

// Césped alpino de hombro: pasto corto y ralo, verde oliva que amarillea con
// la cota; la solana más pajiza.
glm::vec3 Palette::alpine_turf(float y, float sunny) const {
    const float alt_k = glm::clamp((y - sea_level_ - tree_line_) / rock_span_, 0.0f, 1.0f);
    const glm::vec3 c = glm::mix(glm::vec3{0.40f, 0.50f, 0.25f}, glm::vec3{0.53f, 0.52f, 0.34f}, alt_k);
    return c * glm::vec3{1.0f + 0.06f * sunny, 1.0f + 0.02f * sunny, 1.0f - 0.08f * sunny};
}

// Roca de montaña por FORMA, no por cota (iter. 7): el material Rock de la
// ecología marca dónde el suelo es delgado, pero a escala de faceta la roca
// aflora en paredes, aristas y espolones; los hombros tendidos que no son
// cresta retienen césped alpino y los canales de pendiente media al pie de
// las paredes guardan canchal gris.
// Umbral de retención del césped alpino: en la base del roquedo (junto al
// límite del bosque) aguanta laderas de ~43°, cerca de la nieve solo los
// rellanos; las vaguadas acumulan coluvión (más), las aristas lo pierden
// (menos) y un ruido de ~170 m modula el umbral (no el resultado): el
// contacto roca/césped sube por canales y baja por espolones, no sigue cota.
glm::vec3 Palette::mountain_rock(glm::vec3 c, const FaceCtx& f) const {
    const Relief& r = f.relief;
    const float ridge = glm::smoothstep(0.0f, kConcavityFull, -r.concavity);
    const float hollow = glm::smoothstep(0.0f, kConcavityFull, r.concavity);
    const float alt_k = glm::clamp((f.y - sea_level_ - tree_line_)
                                       / std::max(snow_line_ - tree_line_, 50.0f),
                                   0.0f, 1.0f);
    const float tan_lim = glm::mix(0.95f, 0.45f, alt_k) + 0.25f * hollow - 0.30f * ridge
        + 0.24f * (value_noise(f.cx * 0.006f + 41.0f, f.cz * 0.006f - 13.0f) - 0.5f);
    const float soil_time = volcanic_ ? glm::smoothstep(kTurfSoilLoYr, kTurfSoilHiYr,
                                                        surface_age_at(f.cx, f.cz))
                                      : 1.0f;
    // En un cañón estratificado árido o sobre roca de bioma desnudo los bancos
    // planos son lutita/arenisca expuesta, no césped alpino verde.
    const float biome_turf = data_->strata.empty()
                                 ? (1.0f - ground_look_at(*data_, f.cx, f.cz).bare_soil)
                                 : 0.0f;
    const float turf = soil_time * biome_turf
                     * (1.0f - glm::smoothstep(tan_lim - 0.12f, tan_lim + 0.12f, r.tan_slope));
    const float talus = glm::smoothstep(0.32f, 0.55f, r.tan_slope)
                      * (1.0f - glm::smoothstep(0.80f, 1.05f, r.tan_slope)) * hollow;
    const glm::vec3 scree_c = glm::mix(c, scree_fresh_, 0.55f) * kScreeBrighten;
    c = glm::mix(c, scree_c, pick(talus, f, 0x3Bu));
    return glm::mix(c, alpine_turf(f.y, f.sunny), pick(turf, f, 0x5Du));
}

// Afloramiento en la pradera de montaña: paredes por encima de ~45° en
// cualquier cota y, sobre el bosque, espolones y aristas de pendiente media.
float Palette::outcrop_cover(Material m, const FaceCtx& f) const {
    const Relief& r = f.relief;
    const float y = f.y;
    const float alt_k = glm::smoothstep(0.6f * tree_line_, 1.0f * tree_line_, y - sea_level_);
    const float ridge = glm::smoothstep(0.0f, kConcavityFull, -r.concavity);
    const float cliff = glm::smoothstep(0.95f, 1.30f, r.tan_slope);
    // Sobre el bosque la pared aflora antes (suelo alpino delgado): lenguas
    // de roca que bajan por las caras empinadas y no un límite de cota.
    const float crag = alt_k * std::max(ridge * glm::smoothstep(0.55f, 0.85f, r.tan_slope),
                                        glm::smoothstep(0.85f, 1.10f, r.tan_slope));
    return pick(std::max(cliff, crag), f, 0x61u) * (m == Material::Forest ? 0.3f : 1.0f);
}

glm::vec3 Palette::grass_outcrop(glm::vec3 c, Material m, const FaceCtx& f) const {
    const float k = outcrop_cover(m, f);
    return k > 0.0f ? glm::mix(c, rock(f.y, 0.3f, f.cx, f.cz, f.cx, f.cz), k) : c;
}

// Hierba y bosque: lluvia, orientación y pendiente de la cara; en montaña,
// afloramientos de pared y arista.
glm::vec3 Palette::grass_face(glm::vec3 c, Material m, const FaceCtx& f) const {
    // Lluvia relativa (media 1 en tierra): más agua → verde más hondo y
    // saturado; menos → hacia el pajizo del agostado.
    const float rain = field_at(data_->precipitation, data_->precip_res, f.cx, f.cz, 1.0f);
    const float wet = glm::clamp((rain - 1.0f) * 0.8f, -0.4f, 0.4f);
    c = glm::mix(c, c * glm::vec3{0.82f, 1.0f, 0.74f}, std::max(wet, 0.0f));
    c = glm::mix(c, kStraw, 0.5f * std::max(-wet, 0.0f));
    // Solana más seca y cálida; umbría más fresca y verde.
    c *= glm::vec3{1.0f + 0.07f * f.sunny, 1.0f + 0.03f * f.sunny, 1.0f - 0.10f * f.sunny};
    // Suelo delgado en las caras empinadas: verde oliva apagado.
    c = glm::mix(c, c * glm::vec3{0.96f, 0.90f, 0.78f}, glm::smoothstep(0.12f, 0.45f, f.slope));
    return f.mountain ? grass_outcrop(c, m, f) : c;
}

// Meteorización de la roca de montaña (iter. 9: la cresta era un único gris
// plano). Tres capas físicas, todas por cara:
// - Matiz por macizo (~70 m): óxidos cálidos frente a roca fresca fría; la
//   cota enfría el matiz (menos alteración química con el frío).
// - Líquenes crustáceos: en caras estables (ni pared lavada ni canchal), con
//   lluvia y lejos de la nieve; ocre amarillento, naranja en solana.
// - Pátina oscura de escorrentía en las paredes de umbría.
glm::vec3 Palette::rock_weathering(glm::vec3 c, const FaceCtx& f) const {
    const float alt_k = glm::clamp((f.y - sea_level_ - tree_line_)
                                       / std::max(data_->max_height_m - sea_level_ - tree_line_, 50.0f),
                                   0.0f, 1.0f);
    const float massif = value_noise(f.cx * 0.014f + 23.0f, f.cz * 0.014f - 61.0f)
                       + 0.35f * (face_hash01(f.id * 3u + 0x51u) - 0.5f) - 0.5f;
    const float warm = glm::clamp(massif * 1.8f + 0.15f - 0.25f * alt_k, -1.0f, 1.0f);
    c *= crystalline_
             ? glm::mix(glm::vec3{0.96f, 0.99f, 1.04f}, glm::vec3{1.05f, 1.00f, 0.94f},
                        0.5f + 0.5f * warm)
             : glm::mix(glm::vec3{0.93f, 0.98f, 1.07f}, glm::vec3{1.10f, 1.00f, 0.86f},
                        0.5f + 0.5f * warm);
    const float rain = field_at(data_->precipitation, data_->precip_res, f.cx, f.cz, 1.0f);
    const float stable = glm::smoothstep(0.30f, 0.55f, f.relief.tan_slope)
                       * (1.0f - glm::smoothstep(0.95f, 1.35f, f.relief.tan_slope));
    const float lichen = stable * glm::smoothstep(0.75f, 1.25f, rain) * (1.0f - 0.6f * alt_k)
        * glm::smoothstep(0.50f, 0.70f, value_noise(f.cx * 0.045f - 9.0f, f.cz * 0.045f + 33.0f));
    const glm::vec3 lichen_c = glm::mix(glm::vec3{0.55f, 0.54f, 0.36f},
                                        glm::vec3{0.66f, 0.50f, 0.30f},
                                        glm::smoothstep(0.0f, 0.6f, f.sunny));
    if (crystalline_) {
        c = glm::mix(c, kSiliceousLichen, 0.35f * lichen);
        const float seep = glm::smoothstep(
            0.45f, 0.70f, value_noise(f.cx * 0.09f + 5.0f, f.cz * 0.09f - 27.0f));
        return c * (1.0f - kSeepStain * seep * glm::smoothstep(0.8f, 1.3f, f.relief.tan_slope));
    }
    c = glm::mix(c, lichen_c, 0.55f * lichen);
    const float stain = glm::smoothstep(0.9f, 1.4f, f.relief.tan_slope)
                      * glm::smoothstep(0.1f, -0.5f, f.sunny);
    return c * (1.0f - 0.18f * stain);
}

// Roca y canchal: lavado de las caras verticales, pátina de solana y forma de
// la montaña (mountain_rock).
glm::vec3 Palette::rock_face(glm::vec3 c, Material m, const FaceCtx& f) const {
    // Las caras tendidas retienen derrubio y líquenes (más oscuras y
    // pardas); las verticales se lavan y quedan con la fractura clara.
    const float steep = glm::smoothstep(0.25f, 0.65f, f.slope);
    c *= glm::mix(glm::vec3{0.90f, 0.89f, 0.86f}, glm::vec3{1.06f, 1.05f, 1.04f}, steep);
    // Solana cálida (pátina de óxido seca), umbría fría.
    // El gneis no cría esa pátina: solo se aclara al secarse.
    c *= crystalline_
             ? glm::vec3{1.0f + 0.05f * f.sunny, 1.0f + 0.04f * f.sunny, 1.0f + 0.02f * f.sunny}
             : glm::vec3{1.0f + 0.12f * f.sunny, 1.0f + 0.05f * f.sunny, 1.0f - 0.08f * f.sunny};
    if (f.mountain) {
        c = rock_weathering(c, f);
    }
    if (m == Material::Rock && f.mountain) {
        c = mountain_rock(c, f);
    }
    return c;
}

// Nieve: no se sostiene en las paredes ni en la arista que barre el viento;
// asoma la roca de la pared y el límite serpentea en manchas (pick). El resto
// toma el matiz de su cara.
float Palette::snow_bare(const FaceCtx& f) const {
    // Cerca de la cumbre la arista barrida conserva la costra de escarcha: el
    // barrido del viento pesa menos y la pendiente límite sube (snow_shed).
    const float alt_k = glm::clamp((f.y - snow_line_) / (kSummitShedRampFrac * snow_span_),
                                   0.0f, 1.0f);
    const float ridge = glm::smoothstep(0.0f, kConcavityFull, -f.relief.concavity)
                      * (1.0f - 0.8f * alt_k);
    const float tan_j = f.relief.tan_slope;
    return std::max(snow_shed(f.y, tan_j),
                    ridge * glm::smoothstep(0.40f, 0.70f, tan_j)
                        * glm::smoothstep(-0.4f, 0.4f, f.relief.sunny));
}

// La roca que asoma es la de la pared, con sus estratos y su bandeado
// (con rock_base sola, cada calva era un gris liso sin ninguna cara).
glm::vec3 Palette::snow_wall(const FaceCtx& f) const {
    return rock_weathering(rock(f.y, 0.3f, f.cx, f.cz, f.cx, f.cz) * 0.85f, f);
}

float Palette::fresh_depth_shade(float y, float wx, float wz) const {
    const float wl = water_level_near(wx, wz);
    return std::isnan(wl)
               ? 1.0f
               : 1.0f - kFreshDepthShade * glm::clamp((wl - y) / kFreshDepthRange, 0.0f, 1.0f);
}

// El limo y la grava no se sostienen en la pared por la que baja un torrente:
// ahí el cauce es la roca del macizo. En la llanura aluvial la orilla de corte
// es de limo cohesivo y sigue siéndolo.
float Palette::bed_rock_cover(Material m, const FaceCtx& f) const {
    if (alluvial_ || !is_fresh_bed(m)) {
        return 0.0f;
    }
    return glm::smoothstep(kBedRockTanLo, kBedRockTanHi, f.relief.tan_slope);
}

// (wx, wz) es la posición real del nodo: el calado se mide ahí. Con la del
// serpenteo, en una pared la lámina de aguas arriba quedaba metros por encima y
// ennegrecía roca emergida.
glm::vec3 Palette::bed_face(glm::vec3 c, Material m, const FaceCtx& f, float wx,
                            float wz) const {
    const float k = bed_rock_cover(m, f);
    if (k <= 0.0f) {
        return c;
    }
    // rock_face con el material del lecho: la misma roca de la pared de al
    // lado, sin el césped de hombro que mountain_rock pone en las vaguadas.
    const glm::vec3 wall = rock_face(rock(f.y, 0.3f, f.cx, f.cz, f.cx, f.cz), m, f)
                         * fresh_depth_shade(f.y, wx, wz) * ground_tint(wx, wz);
    return glm::mix(c, wall, k);
}

glm::vec3 Palette::snow_face(glm::vec3 c, const FaceCtx& f) const {
    return glm::mix(c * snow_aspect_tint(f.sunny), snow_wall(f), pick(snow_bare(f), f, 0x29u));
}

// Insolación de la cara relativa a la de un llano (1 = llano, >1 solana,
// <1 umbría) con el sol fijo del mundo — la misma radiación que la ecología
// usa para el balance hídrico. El relieve a escala fija solo se mide donde
// decide algo: montaña (sobre kReliefMinFrac del límite del bosque) o cara
// empinada.
Palette::FaceCtx Palette::face_ctx(Material m, glm::vec3 n, float y, float cx, float cz,
                                   std::uint32_t id, float facet_m) const {
    FaceCtx f;
    f.slope = glm::clamp(1.0f - n.y, 0.0f, 1.0f);
    f.sunny = sunny_of(n);
    f.y = y;
    f.cx = cx;
    f.cz = cz;
    f.id = id;
    f.mountain = y - sea_level_ > kReliefMinFrac * tree_line_ || f.slope > 0.25f;
    if (f.mountain || m == Material::Snow || is_fresh_bed(m)) {
        f.relief = relief_at(cx, cz, facet_m);
    }
    return f;
}

glm::vec3 Palette::face(glm::vec3 base, Material m, glm::vec3 n, float y, float cx,
                        float cz, std::uint32_t id, float facet_m) const {
    if (barren_) {
        return barren_face(base, id);
    }
    const FaceCtx f = face_ctx(m, n, y, cx, cz, id, facet_m);
    glm::vec3 c = base;
    if (m == Material::Grass || m == Material::Forest) {
        c = grass_face(c, m, f);
    } else if (m == Material::Rock || m == Material::Gravel) {
        c = rock_face(c, m, f);
    } else if (m == Material::Snow) {
        c = snow_face(c, f);
    } else if (is_fresh_bed(m)) {
        c = bed_face(c, m, f, cx, cz);
    }
    if (f.mountain && retains_snow(m)) {
        c = glm::mix(c, snow(f.y) * snow_aspect_tint(f.sunny), pick(snow_cover(f), f, 0x17u));
    }
    return glm::clamp(face_variation(c, m, cx, cz, id), glm::vec3{0.0f}, glm::vec3{1.0f});
}

// Media de un campo por celda con núcleo de tienda de 2.5 pasos. `value(i)` = valor de la celda.
template <class Value>
float Palette::node_average(float wx, float wz, float step_m, Value value) const {
    const auto& hf = data_->height;
    const int last = hf.resolution() - 1;
    const float cell = hf.cell_size();
    const float step = std::max(step_m, cell);
    // Índices en múltiplos del paso: el núcleo es continuo en la posición.
    const float fx = (wx + 0.5f * hf.size()) / step;
    const float fz = (wz + 0.5f * hf.size()) / step;
    const int x0 = static_cast<int>(std::floor(fx)) - 2;
    const int z0 = static_cast<int>(std::floor(fz)) - 2;
    constexpr float kRadius = 2.5f;
    const auto tent = [](float d) { return std::max(1.0f - std::abs(d) / kRadius, 0.0f); };
    const float to_cell = step / cell;
    float acc = 0.0f;
    float total = 0.0f;
    for (int j = z0; j < z0 + 6; ++j) {
        const float wj = tent(static_cast<float>(j) - fz);
        const int cz = std::clamp(static_cast<int>(std::lround(static_cast<float>(j) * to_cell)), 0, last);
        for (int i = x0; i < x0 + 6; ++i) {
            const float w = wj * tent(static_cast<float>(i) - fx);
            const int cx = std::clamp(static_cast<int>(std::lround(static_cast<float>(i) * to_cell)), 0, last);
            total += w;
            acc += w * value(static_cast<size_t>(cz) * static_cast<size_t>(last + 1)
                             + static_cast<size_t>(cx));
        }
    }
    return acc / total;
}

float Palette::material_cover(Material m, float wx, float wz, float step_m) const {
    return node_average(wx, wz, step_m,
                        [&](size_t i) { return data_->material[i] == m ? 1.0f : 0.0f; });
}

// La cobertura sale del espesor: la arena se adelgaza hacia el pie de la duna.
// Con el material (arena sí o no por celda) el contacto era una sierra.
float Palette::sand_cover(float wx, float wz, float step_m) const {
    if (data_->sand_m.size() != data_->material.size()) {
        return material_cover(Material::Sand, wx, wz, step_m);
    }
    return node_average(wx, wz, step_m,
                        [&](size_t i) { return sand_sheet_cover(data_->sand_m[i]); });
}

// Parte del color de un nodo que viene de la serie estratificada: el fragment
// sustituye esa parte por la capa que aflora en cada píxel.
float Palette::strata_share(Material m, float forest_density, const FaceCtx& f) const {
    if (data_->strata.empty()) {
        return 0.0f;
    }
    if (m == Material::Rock || m == Material::Snow) {
        return 1.0f;
    }
    if (m == Material::Gravel) {
        return 1.0f - kScreeFreshMix;
    }
    if (m != Material::Grass && m != Material::Forest) {
        return bed_rock_cover(m, f);
    }
    GroundLook look = ground_look_at(*data_, f.cx, f.cz);
    look.succession_yr *= herb_succession_frac_;
    const float bare = bare_soil_fraction(look, dryness_at(f.cx, f.cz),
                                          surface_age_at(f.cx, f.cz), forest_density);
    return std::max(bare, f.mountain ? outcrop_cover(m, f) : 0.0f);
}

Palette::Layers Palette::layers(Material m, float forest_density, float climate, glm::vec3 n,
                                const glm::vec3& p, float cx, float cz, std::uint32_t id,
                                float facet_m) const {
    if (barren_) {
        return {barren_face(barren_ground(*data_, m, p.x, p.z, p.y), id), 0.0f, 0.0f,
                barren_strata_share(*data_, m)};
    }
    const float step = 0.25f * facet_m;
    Layers out;
    const FaceCtx f = face_ctx(m, n, p.y, cx, cz, id, facet_m);
    out.strata = strata_share(m, forest_density, f);
    // La arena del erg tapa el reg: debajo de una celda de arena, grava.
    const bool erg_sand = m == Material::Sand && has_world_sand();
    const Material under = erg_sand ? Material::Gravel : m;
    if (has_world_sand() && (erg_sand || m == Material::Gravel || retains_snow(m))) {
        out.sand = sand_cover(cx, cz, step);
    }
    if (m == Material::Snow) {
        out.base = snow_wall(f);
    } else {
        out.base = ground(under, forest_density, climate, p.y, p.x, p.z, cx, cz);
    }
    if (under == Material::Grass || under == Material::Forest) {
        out.base = grass_face(out.base, under, f);
    } else if (under == Material::Rock || under == Material::Gravel) {
        out.base = rock_face(out.base, under, f);
    } else if (is_fresh_bed(under)) {
        out.base = bed_face(out.base, under, f, p.x, p.z);
    }
    out.base = glm::clamp(face_variation(out.base, under, cx, cz, id), glm::vec3{0.0f},
                          glm::vec3{1.0f});
    out.snow = snow_layer(m, f, facet_m);
    return out;
}

float Palette::snow_layer(Material m, const FaceCtx& f, float facet_m) const {
    if (!has_snow_ || (m != Material::Snow && !retains_snow(m))) {
        return 0.0f;
    }
    const float cells = material_cover(Material::Snow, f.cx, f.cz,
                                       std::max(0.25f * facet_m, kSnowCoverStepM));
    // Más abajo ni la umbría, ni el ventisquero, ni el canal juntos alcanzan
    // la nieve: se ahorran las 13 lecturas del relieve.
    const bool in_reach =
        f.mountain && f.y > snow_floor();
    if (cells <= 0.0f && !in_reach) {
        return 0.0f;
    }
    // La purga de una pared se decide a la escala del alud, no a la del
    // rizado: con el relieve de ~12 m el contacto saltaba nodo a nodo.
    FaceCtx slope = f;
    if (f.mountain || m == Material::Snow) {
        slope.relief = relief_at(f.cx, f.cz, std::max(facet_m, kSnowReliefM));
    }
    const float held = f.mountain ? snow_cover(slope) : 0.0f;
    return std::lerp(held, 1.0f - snow_bare(slope), cells);
}

float Palette::snow_on(Material m, glm::vec3 n, float y, float cx, float cz,
                       float facet_m) const {
    return has_snow_ ? snow_layer(m, face_ctx(m, n, y, cx, cz, 0u, facet_m), facet_m) : 0.0f;
}

// Variación de valor y matiz entre caras: sobre todo por manchas coherentes
// (facet_patch, ±7 % de valor y deriva de matiz por humedad del parche) y solo
// un salto residual por cara (±2-4 %) que separa dos caras vecinas sin pintar
// confeti. Antes el hash por cara (±8-11 %) dominaba y, visto desde el aire,
// cada ladera era ruido de triángulos.
glm::vec3 Palette::face_variation(glm::vec3 c, Material m, float cx, float cz,
                                  std::uint32_t id) const {
    const float patch = facet_patch(cx, cz);
    const float hue_patch = value_noise(cx * 0.016f + 57.0f, cz * 0.016f - 23.0f) - 0.5f;
    const float v = face_hash01(id * 2u + 1u) - 0.5f;
    const float hue = face_hash01(id * 2u + 0x9E37u) - 0.5f;
    if (m == Material::Forest) {
        // Sotobosque en mosaico: hojarasca parda entre las copas por manchas
        // de ~25 m (claros de hojarasca), no cara a cara.
        const float litter = glm::smoothstep(
            0.55f, 0.75f, value_noise(cx * 0.04f - 3.0f, cz * 0.04f + 19.0f));
        c = glm::mix(c, ground_look_at(*data_, cx, cz).litter, 0.40f * litter);
    }
    // En la arena el salto por cara se reduce: de cerca dibujaba triángulos.
    // En la roca, algo mayor: las caras de una pared se separan en valor.
    // La nieve hereda el salto de la roca: sus calvas son roca de pared.
    const float jump = (m == Material::Sand) ? 0.04f
                     : (m == Material::Rock || m == Material::Snow ? 0.10f : 0.05f);
    // La roca separa más el matiz entre caras (cálida/fría) que el suelo.
    const float hue_k = (m == Material::Rock) ? 2.0f : 1.0f;
    const float h = hue_k * (0.10f * hue_patch + 0.03f * hue);
    return c * (1.0f + 0.14f * patch + jump * v)
             * glm::vec3{1.0f + 0.5f * h, 1.0f, 1.0f - 0.5f * h};
}

} // namespace terrain
