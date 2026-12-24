#include "veg/veg_renderer.h"

#include "terrain/biome_field.h"
#include "terrain/ecology.h"
#include "terrain/lithosol.h"
#include "terrain/stand.h"
#include "terrain/world_recipe.h"
#include "veg/canopy_layer.h"
#include "veg/models.h"
#include "veg/ejecta_blocks.h"
#include "veg/shore_plants.h"
#include "veg/snow_mask.h"
#include "veg/species_registry.h"
#include "veg/veg_lod.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace veg {

namespace {

// Celdas de margen sin árboles a cada lado de la lámina de agua (~7 m).
constexpr int kRiparianCells = 3;
constexpr float kOldSurfaceYr = 1.0e9f; // sin campo de edad: superficie antigua
// Un árbol de llanura aluvial alcanza su porte en este tiempo; el regenerado
// más joven se dibuja a esta fracción del porte adulto.
constexpr float kTreeMaturityYr = 60.0f;
constexpr float kSaplingScale = 0.3f;
// Claro ya cerrado por el regenerado: los pies son jóvenes (porte reducido en
// esta fracción) y el matorral sube esta probabilidad por celda.
constexpr float kRegrowthStunt = 0.45f;
constexpr float kRegrowthShrub = 0.08f;
// Siembra sobre roca volcánica con cubierta plena (terrain/lithosol.h): matas
// como en la pradera, algo más de matorral (landa de suelo delgado) y árboles
// sueltos de porte reducido.
constexpr float kLithosolTuft = 0.24f;
constexpr float kLithosolShrub = 0.30f;
// El matorral de suelo delgado no llega a cerrar corros: entre ellos quedan
// matas sueltas (peso del mosaico terrain::shrub_patch).
constexpr float kLithosolPatchiness = 0.5f;
// Herbácea a partir de la que la roca se comporta como prado (florece).
constexpr float kLithosolMeadow = 0.5f;
constexpr float kLithosolTree = 0.011f;
constexpr float kLithosolStunt = 0.6f;
constexpr float kLithosolShrubStunt = 0.75f;

// La orilla misma: hasta donde llega la luz del cauce abierto (~14 m).
constexpr int kBankCells = 6;
// Lianas y epífitas: fracción de árboles de dosel que las lleva, según porte
// (un pie joven aún no tiene de dónde colgarlas).
constexpr float kClimberShare = 0.55f;
constexpr float kClimberMinScale = 0.65f;
constexpr float kClimberFullScale = 1.25f;
// Orientación de la copa en bandera respecto al viento (± rad).
constexpr float kFlagJitterRad = 0.25f;

constexpr float kCellSize = 512.0f; // m: unidad de culling
// Bandas de LOD por distancia 3D de la cámara a la caja de cada tesela.
// match_lod_appearance iguala la planta y el color medio de cada nivel con los
// del LOD0, así que el cambio solo quita detalle interior de la copa: a 350 m
// un árbol de 15 m mide unos 45 píxeles a 1080p y a 900 m, menos de 20. Las
// matas (1-3 m) bajan de nivel mucho antes. Medido en la selva: 40 % menos de
// triángulos en vista oblicua y a ras de suelo que con 600/1500 y 250/500 m.
constexpr LodBands kTreeLods{350.0f, 900.0f};
constexpr LodBands kUnderstoryLods{80.0f, 200.0f};
// Con recorte por oclusión, los tramos de teselas no cruzan bloques de 2x2
// teselas (128 m): una celda entera en un comando tenía siempre una esquina
// cerca y nunca quedaba tapada.
constexpr int kOcclusionRunBlock = 4;

// Texel del dosel lejano (m): del orden de un rodal pequeño, por debajo de
// la faceta del LOD lejano (paso >= 4, ~10 m).
constexpr float kCanopyTexelM = 8.0f;

float hash01(std::uint32_t x, std::uint32_t z, std::uint32_t salt) {
    std::uint32_t h = x * 374761393u + z * 668265263u + salt * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

struct Placement {
    std::array<std::vector<render::Instance>, terrain::kSpeciesCount> species;
    std::vector<render::Instance> rocks;
    std::vector<render::Instance> tufts;
    std::vector<render::Instance> flowers;
    std::vector<render::Instance> bushes;
    std::vector<render::Instance> logs;
};

// Tintes de flor para una fracción de las matas (multiplican el verde base).
// La cabezuela es blanco crema (models.cpp): el tinte fija su color y apenas
// toca la hoja, que ya va oscurecida en el modelo florido.
constexpr glm::vec3 kFlowerTints[] = {
    {1.15f, 1.05f, 0.40f}, // amarillo
    {1.20f, 0.78f, 1.02f}, // rosa
    {1.08f, 1.08f, 1.12f}, // blanco
};

// Tesela (orden Morton) de una instancia en la celda con esquina `origin`.
int tile_of(const render::Instance& inst, const glm::vec2& origin) {
    constexpr float kTileSize = kCellSize / static_cast<float>(kTileSide);
    const int tx = std::clamp(static_cast<int>((inst.pos_scale.x - origin.x) / kTileSize), 0,
                              kTileSide - 1);
    const int tz = std::clamp(static_cast<int>((inst.pos_scale.z - origin.y) / kTileSize), 0,
                              kTileSide - 1);
    return tile_morton(tx, tz);
}

// Copia de `instances` ordenada (estable) por tesela; `start` recibe el
// offset de cada tesela (start[kTilesPerCell] = total).
std::vector<render::Instance> sort_by_tile(const std::vector<render::Instance>& instances,
                                           const glm::vec2& origin,
                                           std::array<unsigned, kTilesPerCell + 1>& start) {
    std::array<unsigned, kTilesPerCell> count{};
    for (const render::Instance& inst : instances) {
        ++count[static_cast<std::size_t>(tile_of(inst, origin))];
    }
    start[0] = 0;
    for (int t = 0; t < kTilesPerCell; ++t) {
        start[static_cast<std::size_t>(t) + 1] = start[static_cast<std::size_t>(t)]
                                               + count[static_cast<std::size_t>(t)];
    }
    std::array<unsigned, kTilesPerCell> cursor{};
    std::copy(start.begin(), start.end() - 1, cursor.begin());
    std::vector<render::Instance> out(instances.size());
    for (const render::Instance& inst : instances) {
        out[cursor[static_cast<std::size_t>(tile_of(inst, origin))]++] = inst;
    }
    return out;
}

// Envolvente de un modelo a escala 1 con todos sus LOD: radio horizontal
// (cualquier giro en Y) y rango de altura. Los LOD simplificados pueden ser
// algo más anchos que el LOD0 (match_lod_appearance).
struct ModelExtent {
    float radius = 0.0f;
    float y_lo = 0.0f;
    float y_hi = 0.0f;
};

ModelExtent extent_of(const ModelData* lods, std::size_t count) {
    ModelExtent e;
    for (std::size_t l = 0; l < count; ++l) {
        for (const render::Vertex& v : lods[l].vertices) {
            e.radius = std::max(e.radius, glm::length(glm::vec2{v.position.x, v.position.z}));
            e.y_lo = std::min(e.y_lo, v.position.y);
            e.y_hi = std::max(e.y_hi, v.position.y);
        }
    }
    return e;
}

// Suelo más bajo que puede recibir la sombra de la vegetación de cada tesela
// de 64 m: el mínimo del heightfield en la tesela y en las de alrededor hasta
// kShadowFloorReachM (lo que recorre la sombra de un árbol alto con el sol
// bajo), menos un margen por el relieve fino y el faldón de las mallas. Con
// el suelo del mundo entero (el fondo marino) la sombra de cada tesela se
// barría cientos de metros y la cascada cercana arrastraba bosque que no
// sombrea nada de lo que ella cubre.
constexpr float kShadowFloorReachM = 512.0f;
constexpr float kShadowFloorMarginM = 8.0f;

class ShadowFloor {
public:
    ShadowFloor(const terrain::Heightfield& hf, float size_m, int tiles)
        : tiles_(std::max(tiles, 1)), floor_(static_cast<std::size_t>(tiles_) * tiles_, 1.0e9f) {
        const float tile_m = kCellSize / static_cast<float>(kTileSide);
        const int res = hf.resolution();
        for (int z = 0; z < res; ++z) {
            const int tz = std::clamp(static_cast<int>((hf.world_z(z) + size_m * 0.5f) / tile_m), 0,
                                      tiles_ - 1);
            for (int x = 0; x < res; ++x) {
                const int tx = std::clamp(
                    static_cast<int>((hf.world_x(x) + size_m * 0.5f) / tile_m), 0, tiles_ - 1);
                float& f = floor_[static_cast<std::size_t>(tz) * tiles_ + tx];
                f = std::min(f, hf.at(x, z));
            }
        }
        // Mínimo en una ventana de ±reach teselas (separable).
        const int reach = static_cast<int>(std::ceil(kShadowFloorReachM / tile_m));
        std::vector<float> tmp(floor_.size());
        for (int pass = 0; pass < 2; ++pass) {
            for (int z = 0; z < tiles_; ++z) {
                for (int x = 0; x < tiles_; ++x) {
                    float m = 1.0e9f;
                    for (int k = -reach; k <= reach; ++k) {
                        const int sx = pass == 0 ? std::clamp(x + k, 0, tiles_ - 1) : x;
                        const int sz = pass == 1 ? std::clamp(z + k, 0, tiles_ - 1) : z;
                        m = std::min(m, floor_[static_cast<std::size_t>(sz) * tiles_ + sx]);
                    }
                    tmp[static_cast<std::size_t>(z) * tiles_ + x] = m;
                }
            }
            floor_.swap(tmp);
        }
        for (float& f : floor_) {
            f -= kShadowFloorMarginM;
        }
    }

    float at(int tx, int tz) const {
        return floor_[static_cast<std::size_t>(std::clamp(tz, 0, tiles_ - 1)) * tiles_
                      + static_cast<std::size_t>(std::clamp(tx, 0, tiles_ - 1))];
    }

private:
    int tiles_;
    std::vector<float> floor_;
};

// Cobertura mínima de copa (capas de copa por texel, canal a del dosel) de
// cada tesela de la celda con esquina `origin`: el texel menos cubierto, para
// que un claro dentro de la tesela no quede oculto por la media.
std::array<float, kTilesPerCell> tile_min_cover(const std::vector<glm::vec4>& texels, int res,
                                                float size_m, const glm::vec2& origin) {
    constexpr float kTileSize = kCellSize / static_cast<float>(kTileSide);
    std::array<float, kTilesPerCell> out{};
    const float to_texel = static_cast<float>(res) / size_m;
    for (int tz = 0; tz < kTileSide; ++tz) {
        for (int tx = 0; tx < kTileSide; ++tx) {
            const float x0 = origin.x + static_cast<float>(tx) * kTileSize + size_m * 0.5f;
            const float z0 = origin.y + static_cast<float>(tz) * kTileSize + size_m * 0.5f;
            const int ix0 = std::clamp(static_cast<int>(std::floor(x0 * to_texel)), 0, res - 1);
            const int iz0 = std::clamp(static_cast<int>(std::floor(z0 * to_texel)), 0, res - 1);
            const int ix1 = std::clamp(static_cast<int>(std::ceil((x0 + kTileSize) * to_texel)) - 1,
                                       ix0, res - 1);
            const int iz1 = std::clamp(static_cast<int>(std::ceil((z0 + kTileSize) * to_texel)) - 1,
                                       iz0, res - 1);
            float cover = 1.0e9f;
            for (int iz = iz0; iz <= iz1; ++iz) {
                for (int ix = ix0; ix <= ix1; ++ix) {
                    cover = std::min(cover,
                                     texels[static_cast<std::size_t>(iz) * res + ix].a);
                }
            }
            out[static_cast<std::size_t>(tile_morton(tx, tz))] = cover;
        }
    }
    return out;
}

// Amplía el AABB de la celda y los de sus teselas con las instancias (ya
// ordenadas por tesela) de un modelo, por su escala.
template <typename CellT>
void grow_bounds(CellT& cell, const ModelExtent& ext,
                 const std::vector<render::Instance>& instances,
                 const std::array<unsigned, kTilesPerCell + 1>& start) {
    const float radius = ext.radius;
    const float y_lo = ext.y_lo;
    const float y_hi = ext.y_hi;
    for (int t = 0; t < kTilesPerCell; ++t) {
        auto& lo = cell.tile_min[static_cast<std::size_t>(t)];
        auto& hi = cell.tile_max[static_cast<std::size_t>(t)];
        for (unsigned i = start[static_cast<std::size_t>(t)];
             i < start[static_cast<std::size_t>(t) + 1]; ++i) {
            const glm::vec3 p{instances[i].pos_scale};
            const float s = instances[i].pos_scale.w;
            lo = glm::min(lo, p + glm::vec3{-radius, y_lo, -radius} * s);
            hi = glm::max(hi, p + glm::vec3{radius, y_hi, radius} * s);
        }
        cell.aabb_min = glm::min(cell.aabb_min, lo);
        cell.aabb_max = glm::max(cell.aabb_max, hi);
    }
}

// Valor del grid cuadrado fres² que cubre el mapa en la celda más cercana.
float field_nearest(const std::vector<float>& field, int fres, float size_m,
                    float wx, float wz, float fallback) {
    if (fres < 2 || field.size() != static_cast<size_t>(fres) * static_cast<size_t>(fres)) {
        return fallback;
    }
    const float scale = static_cast<float>(fres - 1) / size_m;
    const int x = std::clamp(static_cast<int>(std::lround((wx + size_m * 0.5f) * scale)),
                             0, fres - 1);
    const int z = std::clamp(static_cast<int>(std::lround((wz + size_m * 0.5f) * scale)),
                             0, fres - 1);
    return field[static_cast<size_t>(z) * static_cast<size_t>(fres) + x];
}

// Tinte de copa por instancia (rgb que multiplica el color del modelo, tronco
// incluido). Un dosel real visto de lejos no es de un solo verde: cada árbol
// difiere en vigor y fenología (valor ±12 %, matiz entre verde azulado y
// verde amarillento) y la frondosa varía más que la conífera. El clima fija
// la media: el estrés hídrico (déficit 1 − ET/PET, el mismo campo que agosta
// la hierba en la paleta) amarillea y aclara la copa; el frío la azulea. Los
// hashes solo reparten la variación individual alrededor de esa media.
// vigor: tinte común del rodal (terrain::stand_vigor), que desplaza el matiz
// de toda la mancha: los rodales jóvenes amarillean, los viejos se oscurecen.
// Lectura por grupo funcional (dirección de arte): conífera perenne oscura y
// azulada, frondosa clara y amarillenta; vistos de lejos, los rodales de una
// y otra se distinguen por valor además de por silueta.
constexpr glm::vec3 kConiferCast{0.78f, 0.86f, 0.92f};
constexpr glm::vec3 kBroadleafCast{1.10f, 1.08f, 0.88f};
// Senescencia temprana: en los rodales de menos vigor (edad, suelo pobre) las
// frondosas viran a ocre o a cobre según el rodal. El vigor efectivo baja con
// la cota (frío) y en la solana (estrés hídrico), y la fracción de copas que
// viran crece de forma gradual a lo largo de kSenescentRamp: con un umbral
// neto los rodales otoñales se leían como manchas estampadas.
constexpr glm::vec3 kSenescentCast[2] = {{1.38f, 1.12f, 0.56f}, {1.52f, 0.98f, 0.54f}};
constexpr float kSenescentVigorLo = -0.18f; // vigor bajo el que el rodal amarillea
constexpr float kSenescentRamp = 0.30f;     // anchura de la transición en vigor
constexpr float kSenescentShare = 0.85f;    // fracción máxima de frondosas que viran
// Dirección horizontal hacia el sol canónico (terrain::kSunAzimuthDeg = 135°).
const glm::vec2 kSunXZ{std::cos(terrain::kSunAzimuthDeg * 0.01745329f),
                       std::sin(terrain::kSunAzimuthDeg * 0.01745329f)};

// Variación individual pequeña frente a la del rodal: a media distancia un
// jitter fuerte árbol a árbol se convertía en un moteado de alta frecuencia.
// clump: ruido de ~30 m que agrupa las copas que viran: una frondosa otoñal
// aislada entre verdes se leía como un punto naranja; en corros se lee como
// un grupo de árboles de la misma edad o el mismo suelo.
glm::vec3 canopy_tint(float hue_r, float value_r, float dryness, float climate,
                      bool conifer, bool deciduous, float vigor, float stand_cast,
                      float autumn, float clump, float variety = 1.0f) {
    const float hue = (hue_r - 0.5f) * (conifer ? 0.06f : 0.10f) * variety + 0.30f * vigor;
    glm::vec3 t{1.0f + hue, 1.0f + 0.10f * vigor, 1.0f - 1.6f * hue};
    t *= conifer ? kConiferCast : kBroadleafCast;
    const float stress = std::clamp((dryness - 0.08f) / 0.30f, 0.0f, 1.0f);
    t *= glm::mix(glm::vec3{1.0f}, glm::vec3{1.12f, 1.05f, 0.80f}, 0.6f * stress);
    t *= glm::mix(glm::vec3{1.0f}, glm::vec3{0.92f, 0.96f, 1.05f},
                  0.5f * (1.0f - climate));
    const float turn = std::clamp(
        (kSenescentVigorLo + 0.5f * kSenescentRamp - (vigor - autumn)) / kSenescentRamp,
        0.0f, 1.0f);
    if (deciduous && 0.25f * value_r + 0.75f * clump < kSenescentShare * turn) {
        t *= glm::mix(glm::vec3{1.0f}, kSenescentCast[stand_cast < 0.6f ? 0 : 1],
                      0.55f + 0.45f * turn);
    }
    return t * (1.0f + 0.16f * variety * (value_r - 0.5f)) * (1.0f + 0.30f * vigor);
}

// Hoja apagada hacia un tono (proporción sobre su luminancia). Devuelve el
// tinte que lo consigue sobre el follaje de la especie.
glm::vec3 muted_foliage(const glm::vec3& tint, const glm::vec3& foliage, const glm::vec3& tone,
                        float amount) {
    const glm::vec3 c = tint * foliage;
    const float luma = glm::dot(c, glm::vec3{0.2126f, 0.7152f, 0.0722f});
    return glm::mix(c, luma * tone, glm::clamp(amount, 0.0f, 1.0f))
         / glm::max(foliage, glm::vec3{1e-3f});
}

// Hoja de clima frío: corta, cerosa y con poca clorofila, da un verde más gris
// y pardo que la del bosque templado.
constexpr float kColdFoliageGrey = 0.55f;
constexpr glm::vec3 kColdFoliageTone{1.02f, 1.02f, 0.78f};
glm::vec3 cold_foliage(const glm::vec3& tint, const glm::vec3& foliage, float cold) {
    return muted_foliage(tint, foliage, kColdFoliageTone,
                         kColdFoliageGrey * glm::clamp(cold, 0.0f, 1.0f));
}

// Mata de clima seco (artemisa, sabina rastrera): hoja pequeña cubierta de
// pelo o cera que refleja la luz, gris oliva. Junto al cauce la raíz llega al
// freático y la mata sigue verde.
constexpr float kAridFoliageGrey = 0.75f;
constexpr float kAridScrubFull = 0.30f; // scrub_cover a partir del cual es matorral seco
constexpr glm::vec3 kAridFoliageTone{0.99f, 1.07f, 0.83f};
float arid_foliage(terrain::Biome biome, float riparian) {
    return kAridFoliageGrey * std::min(terrain::scrub_cover(biome) / kAridScrubFull, 1.0f)
         * (1.0f - glm::clamp(riparian, 0.0f, 1.0f));
}

// Probabilidades del sitio para los árboles y arbustos según el rodal:
// claros del régimen de perturbación, espesura del rodal, aclarado en
// pendiente fuerte (suelo somero, deslizamientos) y ecotono bajo el límite
// del bosque (árboles achaparrados y matorral).
struct StandSite {
    float tree_mult = 1.0f;  // multiplica tree_p
    float bush_add = 0.0f;   // matorral extra (orla de claro, ecotono)
    float tuft_add = 0.0f;   // herbáceas extra en el claro
    float scale_mult = 1.0f; // achaparramiento cerca del límite del bosque
    float gap = 0.0f;        // claro del dosel, abierto o en regeneración
};

StandSite stand_site(float wx, float wz, float fd, float slope_tan, float height_above_sea,
                     float tree_line, float gap_regrowth) {
    StandSite s;
    // El claro se reparte entre lo que sigue abierto (pradera) y lo que el
    // regenerado ya ha cerrado (pies jóvenes apretados y matorral).
    const float disturbed = terrain::stand_gap(wx, wz, fd);
    s.gap = disturbed;
    const float gap = disturbed * (1.0f - gap_regrowth);
    const float regrowth = disturbed * gap_regrowth;
    const float steep = std::clamp((slope_tan - 0.55f) / 0.45f, 0.0f, 1.0f);
    const float ecotone = std::clamp(
        (height_above_sea - 0.65f * tree_line) / (0.35f * tree_line), 0.0f, 1.0f);
    // Bosquetes (~12 m): los árboles se agrupan con huecos entre grupos en
    // vez de repartirse uno por celda con la misma separación.
    const float grove = 0.55f + 0.90f * terrain::value_noise(wx * 0.085f + 3.0f,
                                                             wz * 0.085f - 8.0f);
    s.tree_mult = (1.0f - gap) * terrain::stand_thickness(wx, wz) * grove
                * (1.0f - 0.6f * steep) * (1.0f - 0.45f * ecotone);
    s.bush_add = 0.06f * gap * (1.0f - gap) + 0.025f * ecotone + kRegrowthShrub * regrowth;
    s.tuft_add = 0.10f * gap;
    s.scale_mult = (1.0f - 0.45f * ecotone) * (1.0f - kRegrowthStunt * regrowth);
    return s;
}

// Lianas y epífitas del bioma sobre un árbol de fuste limpio: misma posición y
// giro que su huésped y escala según la altura de este. No son árboles nuevos:
// llenan el espacio entre el suelo y la copa.
void add_climber(Placement& cell, terrain::Biome biome, terrain::Species host,
                 const SpeciesVisual& host_look, const render::Instance& tree,
                 float canopy_height_m, float roll) {
    if (host != terrain::Species::TropicalCanopy && host != terrain::Species::TropicalKapok) {
        return;
    }
    const auto climber = terrain::pick_species(biome, terrain::GrowthForm::Climber, {}, 0.0f);
    const float share = kClimberShare
                      * glm::smoothstep(kClimberMinScale, kClimberFullScale, tree.pos_scale.w);
    if (!climber || roll >= share) {
        return;
    }
    render::Instance inst = tree;
    inst.pos_scale.w = tree.pos_scale.w * host_look.height_m / canopy_height_m;
    cell.species[static_cast<std::size_t>(*climber)].push_back(inst);
}

} // namespace

VegRenderer::VegRenderer(const terrain::TerrainData& data,
                         const terrain::DetailSampler& sampler) {
    const auto& hf = data.height;
    const int res = hf.resolution();
    const auto& cfg = data.config;

    const int cells_per_side =
        std::max(1, static_cast<int>(std::ceil(cfg.size_m / kCellSize)));
    std::vector<Placement> placements(
        static_cast<size_t>(cells_per_side) * cells_per_side);

    const auto cell_of = [&](float wx, float wz) -> Placement& {
        const int cx = std::clamp(
            static_cast<int>((wx + cfg.size_m * 0.5f) / kCellSize), 0, cells_per_side - 1);
        const int cz = std::clamp(
            static_cast<int>((wz + cfg.size_m * 0.5f) / kCellSize), 0, cells_per_side - 1);
        return placements[static_cast<size_t>(cz) * cells_per_side + cx];
    };

    // Muestreo por celda del heightfield (~2.4 m): probabilidades acumuladas
    // por material. Con p_tuft=0.05 sale ~1 mata / 120 m² de pradera.
    const std::uint32_t salt = cfg.seed;
    const float tree_line =
        std::max(data.treeline_m > 0.0f ? data.treeline_m : cfg.treeline_m, 1.0f);
    CanopyAccumulator crowns(
        cfg.size_m, std::clamp(static_cast<int>(cfg.size_m / kCanopyTexelM), 64, 2048));
    // Un mundo sin vida no tiene plantas que poblar (ni en el regolito, que
    // usa el material de arena).
    const int life_rows = terrain::recipe_for(cfg.world).has_life ? res - 2 : 2;
    // Especies por bioma y nicho (terrain/biome.h) y su malla (registro).
    std::vector<SpeciesVisual> visuals;
    visuals.reserve(terrain::kSpeciesCount);
    for (std::size_t s = 0; s < terrain::kSpeciesCount; ++s) {
        visuals.push_back(species_visual(static_cast<terrain::Species>(s)));
    }
    const bool has_biomes = data.biome.size() == data.material.size();
    const bool alluvial = terrain::recipe_for(cfg.world).graded_rivers;
    const std::vector<float> riparian =
        has_biomes ? terrain::riparian_niche(data) : std::vector<float>{};
    const terrain::EcoClimate eco_climate = terrain::make_eco_climate(cfg);
    const CoastNiche coast(data);
    const terrain::LithosolMapper lithosol(data);
    const SnowMask snow_mask(data, sampler);
    const float leeward_yaw = std::atan2(data.wind.y, data.wind.x);
    const float canopy_height_m =
        visuals[static_cast<std::size_t>(terrain::Species::TropicalCanopy)].height_m;
    for (int z = 2; z < life_rows; ++z) {
        for (int x = 2; x < res - 2; ++x) {
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(res)
                           + static_cast<size_t>(x);
            if (!std::isnan(data.hydrology.water_level[i])) {
                continue; // celda con lámina de agua: nada de vegetación
            }
            const auto m = data.material[i];

            float tree_p = 0.0f;
            float rock_p = 0.0f;
            float tuft_p = 0.0f;
            float bush_p = 0.0f;
            float boulder_p = 0.0f;
            float log_p = 0.0f;
            // Rocas sueltas (rock/boulder) ELIMINADAS (feedback 2026-07-08:
            // "quitar los peñascos, no parecen realistas"). La roca real
            // queda como material del terreno (acantilados, canchales); ya no
            // se salpican modelos de pedrusco por la hierba ni la montaña.
            // Árboles: densidad muy subida (feedback: "muchísimos más árboles
            // en la montaña"); la treeline extendida en el generador los sube
            // en cota.
            // Copa GRADUADA por forest_density (auditoría 2026-07-09): antes el
            // bosque paraba en seco al cruzar la frontera de material (muro de
            // coníferas, density 0.155→0.011 en una celda), mientras el COLOR
            // del suelo ya verdeaba gradual con forest_density → el desajuste
            // cantaba. Ahora la probabilidad de árbol decae suave hacia el
            // claro con la misma señal, así árbol y verdor se apagan juntos.
            const float fd = data.forest_density[i];
            const float canopy = std::clamp((fd - 0.12f) / 0.45f, 0.0f, 1.0f);
            StandSite site;
            bool thin_meadow = false; // césped continuo sobre roca volcánica
            const terrain::Biome biome =
                has_biomes ? data.biome[i] : terrain::Biome::TemperateForest;
            if (m == terrain::Material::Forest || m == terrain::Material::Grass) {
                const float cwx = hf.world_x(x);
                const float cwz = hf.world_z(z);
                const glm::vec3 cn = sampler.normal_near(cwx, cwz);
                site = stand_site(
                    cwx, cwz, fd,
                    std::sqrt(std::max(0.0f, 1.0f - cn.y * cn.y)) / std::max(cn.y, 1e-3f),
                    hf.at(x, z) - cfg.sea_level, tree_line, terrain::gap_regrowth(biome));
            }
            switch (m) {
                case terrain::Material::Forest:
                    tree_p = 0.16f * canopy * site.tree_mult;
                    tuft_p = 0.085f + site.tuft_add;
                    bush_p = 0.012f + site.bush_add; log_p = 0.0030f;
                    break;
                case terrain::Material::Grass:
                    // Árboles dispersos de pradera + cola de la copa que se
                    // adentra en el claro (canopy>0 en la franja de transición).
                    tree_p = (0.011f + 0.15f * canopy) * site.tree_mult;
                    tuft_p = 0.200f; bush_p = 0.010f + site.bush_add;
                    break;
                case terrain::Material::Sand:
                    if (terrain::recipe_for(cfg.world).aeolian_sand) {
                        // Erg móvil hiperárido: la arena en transporte no
                        // sostiene matas de playa.
                        break;
                    }
                    if (data.wave_energy.size() == data.material.size()
                        && data.wave_energy[i] <= 0.0f) {
                        // Ribera de cauce (no playa): juncos y sauces bajos.
                        tuft_p = 0.15f; bush_p = 0.03f;
                    } else {
                        tuft_p = 0.008f; // hierba rala de duna
                    }
                    break;
                case terrain::Material::Marsh:
                    // Marisma: pura vegetación herbácea en la realidad —
                    // estaba estéril (auditoría Fase B). Matas densas de
                    // junco y algún arbusto; sin árboles (suelo anegado).
                    tuft_p = 0.120f;
                    bush_p = 0.006f;
                    break;
                case terrain::Material::Rock: {
                    const terrain::LithosolCover thin = lithosol.at(x, z);
                    tree_p = kLithosolTree * thin.tree * terrain::biome_traits(biome).tree_density;
                    tuft_p = kLithosolTuft * thin.herb; // ya escalada por el bioma
                    bush_p = kLithosolShrub * thin.shrub
                           * std::lerp(1.0f,
                                       terrain::shrub_patch(hf.world_x(x), hf.world_z(z)),
                                       kLithosolPatchiness);
                    thin_meadow = thin.herb > kLithosolMeadow;
                    site.scale_mult = kLithosolStunt;
                    break;
                }
                default:
                    break;
            }
            // El bioma escala la densidad de pies, la cubierta herbácea y el
            // matorral leñoso (estepa rala, selva cerrada).
            const terrain::BiomeTraits& traits = terrain::biome_traits(biome);
            const bool vegetated =
                m == terrain::Material::Forest || m == terrain::Material::Grass;
            if (vegetated) {
                tree_p *= traits.tree_density;
                tuft_p *= traits.grass_cover;
                bush_p += traits.shrub_density * terrain::shrub_patch(hf.world_x(x), hf.world_z(z));
            }
            // Sucesión primaria sobre aluvión reciente: la barra recién
            // depositada está desnuda, luego llega la hierba y después el
            // matorral, bastante antes que el dosel (que ya limita la
            // ecología con la misma edad de superficie).
            float young_growth = 1.0f;
            if (vegetated && alluvial) {
                const float age = field_nearest(data.surface_age_yr, data.litho_res, cfg.size_m,
                                                hf.world_x(x), hf.world_z(z), kOldSurfaceYr);
                tuft_p *= terrain::cover_succession(biome, age, terrain::kAlluvialHerbFrac);
                bush_p *= terrain::cover_succession(biome, age, terrain::kAlluvialShrubFrac);
                // El árbol no es más viejo que el suelo donde arraiga: en la
                // barra reciente todo es regenerado joven.
                young_growth = std::clamp(std::sqrt(age / kTreeMaturityYr), kSaplingScale, 1.0f);
            }
            // Ribera despejada: un árbol a menos de kRiparianCells de la lámina
            // de agua tapaba con su copa (radio 3-5 m) un cauce de pocos metros
            // y el río se veía a trozos, como si fallara (Rodrigo 2026-10-30).
            if (tree_p > 0.0f && water_within(data, x, z, kRiparianCells)) {
                tree_p = 0.0f;
            }
            const float total_p = tree_p + rock_p + tuft_p + bush_p + boulder_p + log_p;
            const float roll = hash01(static_cast<std::uint32_t>(x),
                                      static_cast<std::uint32_t>(z), salt);
            if (roll >= total_p) {
                continue;
            }

            // Jitter subcelda para romper la rejilla.
            const float jx = (hash01(static_cast<std::uint32_t>(x),
                                     static_cast<std::uint32_t>(z), salt + 1) - 0.5f)
                           * hf.cell_size();
            const float jz = (hash01(static_cast<std::uint32_t>(x),
                                     static_cast<std::uint32_t>(z), salt + 2) - 0.5f)
                           * hf.cell_size();
            const float wx = hf.world_x(x) + jx;
            const float wz = hf.world_z(z) + jz;
            const float wy = sampler.height(wx, wz);
            if (wy < cfg.sea_level + 0.4f) {
                continue;
            }

            // La nieve quita plantas con un sorteo propio: las que quedan
            // conservan su sitio, su especie y su porte.
            const float snow = snow_mask.at(wx, wz);
            const float snow_roll = hash01(static_cast<std::uint32_t>(x),
                                           static_cast<std::uint32_t>(z), salt + 18);
            if (roll >= tree_p && snow_roll >= herb_snow_share(snow)) {
                continue;
            }

            const float scale_r = hash01(static_cast<std::uint32_t>(x),
                                         static_cast<std::uint32_t>(z), salt + 3);
            const float yaw = hash01(static_cast<std::uint32_t>(x),
                                     static_cast<std::uint32_t>(z), salt + 4)
                            * 6.2831853f;
            // Luz baked en los modelos (feedback 2026-07-10 "que los modelos
            // tengan luz"): la instancia recibe la sombra arrojada y el AO del
            // terreno en su base → los árboles/matas en la sombra de una montaña
            // se oscurecen como el suelo. Va en el tinte (no hay v_light por
            // instancia); un árbol al sol queda a plena luz.
            // Suave: dentro del alcance de la CSM la sombra real ya oscurece
            // la copa; esto solo asienta los árboles lejanos en la umbría.
            const float veg_light = (0.70f + 0.30f * sampler.shadow_at(wx, wz))
                                  * (0.75f + 0.25f * sampler.sky_ao_at(wx, wz));
            const float value_r = hash01(static_cast<std::uint32_t>(x),
                                         static_cast<std::uint32_t>(z), salt + 5);
            const float tint = (0.85f + 0.30f * value_r) * veg_light;
            const float hue_r = hash01(static_cast<std::uint32_t>(x),
                                       static_cast<std::uint32_t>(z), salt + 12);
            const float site_dry = field_nearest(data.dryness, data.precip_res,
                                                 cfg.size_m, wx, wz, 0.1f);
            const float site_climate = data.climate[i];
            const float vigor = terrain::stand_vigor(wx, wz);
            // Otoño adelantado con la cota (frío) y en la solana (sequía).
            const glm::vec3 sn = sampler.normal_near(wx, wz);
            const float autumn =
                0.22f * std::clamp((wy - cfg.sea_level) / tree_line, 0.0f, 1.0f)
                + 0.25f * (sn.x * kSunXZ.x + sn.z * kSunXZ.y);
            // Ocre o cobre por rodal (~110 m), no por árbol.
            const float stand_cast = terrain::value_noise(wx * 0.009f - 23.0f,
                                                          wz * 0.009f + 11.0f);
            const float clump = terrain::value_noise(wx * 0.033f + 5.0f, wz * 0.033f - 71.0f);

            Placement& cell = cell_of(wx, wz);
            terrain::Niche niche = terrain::site_niche(
                data, eco_climate, x, z, riparian.empty() ? 0.0f : riparian[i]);
            niche.coast = coast.at(wx, wz);
            niche.gap = site.gap;
            if (m == terrain::Material::Rock) {
                niche.rocky = 1.0f; // litosol: solo arraiga lo que tolera la piedra
            }
            niche.bank = niche.riparian > 0.0f && water_within(data, x, z, kBankCells) ? 1.0f : 0.0f;
            if (roll < tree_p) {
                // Especie por bioma y nicho (ribera, umbría, frío del piso,
                // suelo pedregoso). La tirada va por rodales (manchas de
                // ~250 m) con poco ruido individual: casi todos los rodales
                // son puros y la mezcla queda en sus bordes, en vez del
                // salpicado oscuro/claro de copas sueltas.
                const float stand_u = std::clamp(
                    0.5f + 1.6f * terrain::stand_composition(wx, wz)
                        + 0.3f * (hash01(static_cast<std::uint32_t>(x),
                                         static_cast<std::uint32_t>(z), salt + 6) - 0.5f),
                    0.0f, 0.999f);
                // En la selva la mayoría de los pies tiran su especie uno a
                // uno: el dosel es una mezcla, no un mosaico de rodales puros.
                const bool mixed = hash01(static_cast<std::uint32_t>(x),
                                          static_cast<std::uint32_t>(z), salt + 15)
                                 < terrain::canopy_mixing(biome);
                const float u = mixed ? 0.999f * hash01(static_cast<std::uint32_t>(x),
                                                        static_cast<std::uint32_t>(z), salt + 16)
                                      : stand_u;
                const auto species =
                    terrain::pick_species(biome, terrain::GrowthForm::Tree, niche, u);
                if (!species) {
                    continue;
                }
                const SpeciesVisual& look = visuals[static_cast<std::size_t>(*species)];
                if (snow_roll >= tree_snow_share(snow, look.conifer, scale_r)) {
                    continue;
                }
                // Distribución de EDAD (feedback 2026-07-08 "distintos tamaños"):
                // curva cuadrática → muchos árboles jóvenes pequeños y pocos
                // maduros grandes (0.5–2.0×), como un bosque real, en vez del
                // rango estrecho y uniforme anterior.
                // Edad común del rodal (~80 m) por encima del reparto
                // individual: manchas de regenerado bajo junto a rodales
                // maduros, y no un tapiz de copas iguales.
                const float stand_age = terrain::value_noise(wx * 0.0125f + 9.0f,
                                                             wz * 0.0125f - 51.0f);
                const float scale = (0.55f + 1.05f * scale_r * std::sqrt(scale_r))
                                  * (0.70f + 0.60f * stand_age) * site.scale_mult * look.scale
                                  * young_growth;
                // Base bien hundida: en pendiente los troncos no quedan al aire.
                const glm::vec3 crown =
                    look.living ? cold_foliage(
                                      canopy_tint(hue_r, value_r, site_dry, site_climate, look.conifer,
                                                  look.deciduous, vigor, stand_cast, autumn, clump,
                                                  terrain::canopy_variety(biome)),
                                      look.foliage, niche.cold)
                                : glm::vec3{0.85f + 0.30f * value_r};
                const glm::vec3 t = crown * veg_light;
                // La copa en bandera apunta a sotavento; el resto gira al azar.
                const float heading = *species == terrain::Species::AtlanticWindpine
                                          ? leeward_yaw + kFlagJitterRad * (yaw / 3.14159265f - 1.0f)
                                          : yaw;
                render::Instance inst{{wx, wy - 0.35f * scale, wz, scale},
                                      {t.r, t.g, t.b, heading}};
                // El dosel lejano recibe el color sin la luz horneada: el
                // terreno ya aplica la suya (sombra y AO) a la faceta.
                if (look.crown_radius_m > 0.0f) {
                    crowns.add(wx, wz, look.crown_radius_m * scale, crown * look.foliage);
                }
                cell.species[static_cast<std::size_t>(*species)].push_back(inst);
                add_climber(cell, biome, *species, look, inst, canopy_height_m,
                            hash01(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(z),
                                   salt + 17));
            } else if (roll < tree_p + rock_p) {
                const float scale = 0.4f + 1.8f * scale_r;
                cell.rocks.push_back(render::Instance{{wx, wy - 0.3f * scale, wz, scale},
                                                      {tint, tint, tint, yaw}});
            } else if (roll < tree_p + rock_p + tuft_p) {
                const float scale = 0.6f + 0.7f * scale_r;
                glm::vec3 t{tint, tint, tint};
                // Una fracción de las matas florece.
                const float flower = hash01(static_cast<std::uint32_t>(x),
                                            static_cast<std::uint32_t>(z), salt + 7);
                // Las flores van por prados (~40 m), un color dominante por
                // mancha: un prado florido real no es un salpicado uniforme.
                const float meadow = terrain::value_noise(wx * 0.025f - 9.0f, wz * 0.025f + 33.0f);
                const float bloom = 0.42f * glm::smoothstep(0.45f, 0.75f, meadow);
                // Herbáceas del bioma: el pasto de estepa o de sabana es pajizo.
                t *= traits.grass_color / terrain::kAtlanticGrass;
                const render::Instance inst{{wx, wy - 0.04f, wz, scale}, {t.r, t.g, t.b, yaw}};
                if (flower < bloom && (m == terrain::Material::Grass || thin_meadow)) {
                    const auto hue = static_cast<size_t>(
                        3.0f * terrain::value_noise(wx * 0.012f + 4.0f, wz * 0.012f - 6.0f)
                        + 0.3f * flower) % 3;
                    t = kFlowerTints[hue] * tint * traits.grass_color / terrain::kAtlanticGrass;
                    cell.flowers.push_back(
                        render::Instance{inst.pos_scale, {t.r, t.g, t.b, yaw}});
                } else {
                    cell.tufts.push_back(inst);
                }
            } else if (roll < tree_p + rock_p + tuft_p + bush_p) {
                // Mata leñosa del bioma (salvia, sabina rastrera, sotobosque
                // tropical) por nicho; sin especies propias, el arbusto de
                // sotobosque genérico.
                const auto shrub = terrain::pick_species(
                    biome, terrain::GrowthForm::Shrub, niche,
                    hash01(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(z),
                           salt + 14));
                const SpeciesVisual* look =
                    shrub ? &visuals[static_cast<std::size_t>(*shrub)] : nullptr;
                const float stunt = m == terrain::Material::Rock ? kLithosolShrubStunt : 1.0f;
                const float scale =
                    (0.6f + 0.9f * scale_r) * (look ? look->scale : 1.0f) * stunt;
                // Arbusto de sotobosque: algo más oscuro y menos amarillo que
                // la copa frondosa (a la sombra del dosel); con el tinte de
                // copa tal cual de cerca se leía como una bola verde lima.
                const bool living = look == nullptr || look->living;
                const glm::vec3 green =
                    (living ? canopy_tint(hue_r, value_r, site_dry, site_climate,
                                          look != nullptr && look->conifer,
                                          look == nullptr || look->deciduous, vigor, stand_cast,
                                          autumn, clump)
                                  * glm::vec3{0.82f, 0.86f, 0.98f}
                            : glm::vec3{0.85f + 0.30f * value_r})
                    * veg_light;
                const glm::vec3 t =
                    living && look != nullptr
                        ? muted_foliage(green, look->foliage, kAridFoliageTone,
                                        arid_foliage(biome, niche.riparian))
                        : green;
                const render::Instance inst{{wx, wy - 0.08f, wz, scale}, {t.r, t.g, t.b, yaw}};
                (shrub ? cell.species[static_cast<std::size_t>(*shrub)] : cell.bushes)
                    .push_back(inst);
            } else if (roll < tree_p + rock_p + tuft_p + bush_p + boulder_p) {
                // Roca grande con séquito: 2-3 rocas medianas alrededor.
                const float scale = 2.6f + 3.0f * scale_r;
                cell.rocks.push_back(render::Instance{{wx, wy - 0.25f * scale, wz, scale},
                                                      {tint, tint, tint, yaw}});
                const int companions = 2 + static_cast<int>(
                    hash01(static_cast<std::uint32_t>(x),
                           static_cast<std::uint32_t>(z), salt + 8) * 2.0f);
                for (int c = 0; c < companions; ++c) {
                    const float ca = hash01(static_cast<std::uint32_t>(x + c),
                                            static_cast<std::uint32_t>(z), salt + 9)
                                   * 6.2831853f;
                    const float cd = scale * (0.8f + 0.6f * hash01(
                        static_cast<std::uint32_t>(x),
                        static_cast<std::uint32_t>(z + c), salt + 10));
                    const float cwx = wx + cd * std::cos(ca);
                    const float cwz = wz + cd * std::sin(ca);
                    const float cwy = sampler.height(cwx, cwz);
                    const float cscale = 0.6f + 1.1f * hash01(
                        static_cast<std::uint32_t>(x + c),
                        static_cast<std::uint32_t>(z + c), salt + 11);
                    cell.rocks.push_back(
                        render::Instance{{cwx, cwy - 0.2f * cscale, cwz, cscale},
                                         {tint, tint, tint, ca}});
                }
            } else {
                // Troncos SOLO en suelo casi llano (feedback 2026-07-08): la
                // instancia solo gira en yaw (no se inclina), así que en
                // pendiente un extremo del prisma quedaba flotando. Se hunden
                // un poco más para asentarse.
                const glm::vec3 ln = sampler.normal_near(wx, wz);
                const float lslope = std::sqrt(std::max(0.0f, 1.0f - ln.y * ln.y))
                                   / std::max(ln.y, 1e-3f);
                if (lslope < 0.13f) {
                    // Troncos finos (0.5-0.8×, ~0.4-0.6 m de diámetro): a 1.4×
                    // el prisma medía un metro de diámetro, desproporcionado
                    // junto a las facetas de 1.2 m del suelo cercano.
                    const auto fallen =
                        terrain::pick_species(biome, terrain::GrowthForm::Deadwood, niche, 0.0f);
                    if (fallen) {
                        const float size = 0.6f + 0.6f * scale_r;
                        cell.species[static_cast<std::size_t>(*fallen)].push_back(
                            render::Instance{{wx, wy - 0.12f, wz, size}, {tint, tint, tint, yaw}});
                    } else {
                        const float scale = 0.5f + 0.3f * scale_r;
                        cell.logs.push_back(render::Instance{{wx, wy - 0.12f, wz, scale},
                                                             {tint, tint, tint, yaw}});
                    }
                }
            }
        }
    }

    // Bloques de impacto: basalto a medio cubrir del polvo claro del regolito.
    constexpr float kBlockDust = 0.45f;
    constexpr float kBlockGain = 2.1f; // el modelo lleva gris de roca húmeda
    const terrain::RegolithColor regolith = terrain::recipe_for(cfg.world).regolith;
    const auto block_channel = [&](std::size_t c) {
        return kBlockGain * std::lerp(regolith.dark_tint[c], regolith.bright_tint[c], kBlockDust);
    };
    const glm::vec3 block_rgb{block_channel(0), block_channel(1), block_channel(2)};
    for (const BlockSite& b : ejecta_blocks(data, sampler)) {
        const float light = (0.70f + 0.30f * sampler.shadow_at(b.position.x, b.position.z))
                          * (0.75f + 0.25f * sampler.sky_ao_at(b.position.x, b.position.z));
        const glm::vec3 t = block_rgb * (b.value * light);
        cell_of(b.position.x, b.position.z)
            .species[static_cast<std::size_t>(terrain::Species::Boulder)]
            .push_back(render::Instance{{b.position, b.scale}, {t, b.yaw}});
    }
    // Borde del agua: agua quieta, orilla y playa.
    for (const auto& sites : {floating_plants(data), reed_beds(data, sampler),
                              strand_plants(data, sampler)}) {
        for (const PlantSite& p : sites) {
            const float light = (0.70f + 0.30f * sampler.shadow_at(p.position.x, p.position.z))
                              * (0.75f + 0.25f * sampler.sky_ao_at(p.position.x, p.position.z));
            const glm::vec3 t{p.value * light};
            cell_of(p.position.x, p.position.z)
                .species[static_cast<std::size_t>(p.species)]
                .push_back(render::Instance{{p.position, p.scale}, {t, p.yaw}});
        }
    }

    const std::vector<glm::vec4> canopy_texels = crowns.resolve();
    const ShadowFloor floors(hf, cfg.size_m, cells_per_side * kTileSide);
    upload_canopy(canopy_texels, crowns.resolution());

    // Un lote por (celda, malla): recorte por celda y por tesela, LOD por
    // tesela y un solo glMultiDrawElementsIndirect por pase. Las
    // matas/arbustos van en lotes "near" con distancia de dibujo corta (son
    // miles y de cerca es donde importan).
    const ModelData rock = make_rock();
    const ModelData tuft = make_tuft();
    const ModelData flower_tuft = make_flower_tuft();
    const ModelData bush = make_bush();
    const ModelData log_model = make_log();

    // Todas las mallas (cada variante con sus LOD) una sola vez en el buffer
    // común; las instancias de todas las celdas, en un buffer único.
    struct MeshRef {
        int id = 0;
        ModelExtent extent;
    };
    const auto register_lods = [&](const ModelLods& lods) {
        std::vector<render::MeshLodView> views;
        views.reserve(lods.size());
        for (const ModelData& m : lods) {
            views.push_back({&m.vertices, &m.indices});
        }
        return MeshRef{buffers_.add_mesh(views), extent_of(lods.data(), lods.size())};
    };
    const auto register_model = [&](const ModelData& m) {
        return MeshRef{buffers_.add_mesh({render::MeshLodView{&m.vertices, &m.indices}}),
                       extent_of(&m, 1)};
    };
    std::vector<std::vector<MeshRef>> species_meshes(terrain::kSpeciesCount);
    for (std::size_t s = 0; s < terrain::kSpeciesCount; ++s) {
        for (const ModelLods& lods : visuals[s].variants) {
            if (!lods.empty()) {
                species_meshes[s].push_back(register_lods(lods));
            }
        }
    }
    const MeshRef rock_mesh = register_model(rock);
    const MeshRef tuft_mesh = register_model(tuft);
    const MeshRef flower_mesh = register_model(flower_tuft);
    const MeshRef bush_mesh = register_model(bush);
    const MeshRef log_mesh = register_model(log_model);
    buffers_.upload_geometry();
    // Árboles, rocas y troncos en la primera región del buffer de instancias;
    // matas y sotobosque en la segunda (el shader los reconoce por índice).
    std::size_t instance_total = 0;
    std::size_t far_total = 0;
    for (const Placement& p : placements) {
        for (std::size_t s = 0; s < terrain::kSpeciesCount; ++s) {
            instance_total += p.species[s].size();
            if (terrain::species_info(static_cast<terrain::Species>(s)).form
                == terrain::GrowthForm::Tree) {
                far_total += p.species[s].size();
            }
        }
        instance_total += p.rocks.size() + p.tufts.size() + p.flowers.size() + p.bushes.size()
                        + p.logs.size();
        far_total += p.rocks.size() + p.logs.size();
    }
    buffers_.allocate_instances(instance_total, far_total);
    understory_first_ = static_cast<GLuint>(buffers_.second_region_start());

    for (int cz = 0; cz < cells_per_side; ++cz) {
        for (int cx = 0; cx < cells_per_side; ++cx) {
            Placement& p = placements[static_cast<size_t>(cz) * cells_per_side + cx];
            const bool no_species = std::all_of(p.species.begin(), p.species.end(),
                                                [](const auto& v) { return v.empty(); });
            if (no_species && p.rocks.empty() && p.tufts.empty() && p.flowers.empty()
                && p.bushes.empty() && p.logs.empty()) {
                continue;
            }
            for (std::size_t s = 0; s < terrain::kSpeciesCount; ++s) {
                const auto sp = static_cast<terrain::Species>(s);
                const std::size_t n = p.species[s].size();
                if (sp == terrain::Species::Boulder) {
                    counts_.rocks += n;
                } else if (terrain::species_info(sp).form == terrain::GrowthForm::Deadwood) {
                    counts_.logs += n;
                } else if (terrain::species_info(sp).form != terrain::GrowthForm::Tree) {
                    counts_.bushes += n;
                } else if (visuals[s].conifer) {
                    counts_.pines += n;
                } else {
                    counts_.broadleafs += n;
                }
            }
            counts_.rocks += p.rocks.size();
            counts_.tufts += p.tufts.size() + p.flowers.size();
            counts_.bushes += p.bushes.size();
            counts_.logs += p.logs.size();
            Cell cell;
            cell.center = {(-cfg.size_m * 0.5f) + (static_cast<float>(cx) + 0.5f) * kCellSize,
                           (-cfg.size_m * 0.5f) + (static_cast<float>(cz) + 0.5f) * kCellSize};
            const glm::vec2 cell_origin{(-cfg.size_m * 0.5f) + static_cast<float>(cx) * kCellSize,
                                        (-cfg.size_m * 0.5f) + static_cast<float>(cz) * kCellSize};
            // Un lote por malla (todos sus LOD comparten instancias), con las
            // instancias ordenadas por tesela; las cajas de celda y teselas
            // envuelven todos sus LOD.
            const auto add = [&](std::vector<Batch>& dst, const MeshRef& mesh,
                                 const std::vector<render::Instance>& instances) {
                if (instances.empty()) {
                    return;
                }
                Batch batch;
                batch.mesh = mesh.id;
                const std::vector<render::Instance> sorted =
                    sort_by_tile(instances, cell_origin, batch.tile_start);
                batch.first_instance =
                    buffers_.upload_instances(sorted, &dst == &cell.batches_near ? 1 : 0);
                dst.push_back(batch);
                total_instances_ += instances.size();
                grow_bounds(cell, mesh.extent, sorted, batch.tile_start);
            };
            const auto add_variants = [&](std::vector<Batch>& dst,
                                          const std::vector<MeshRef>& variants,
                                          const std::vector<render::Instance>& instances) {
                if (instances.empty() || variants.empty()) {
                    return;
                }
                if (variants.size() == 1) {
                    add(dst, variants[0], instances);
                    return;
                }
                std::vector<std::vector<render::Instance>> buckets(variants.size());
                for (std::size_t i = 0; i < instances.size(); ++i) {
                    buckets[i % variants.size()].push_back(instances[i]);
                }
                for (std::size_t v = 0; v < variants.size(); ++v) {
                    add(dst, variants[v], buckets[v]);
                }
            };
            // Árboles en los lotes lejanos; matas leñosas y bloques, cerca.
            for (std::size_t s = 0; s < terrain::kSpeciesCount; ++s) {
                const bool tree = terrain::species_info(static_cast<terrain::Species>(s)).form
                               == terrain::GrowthForm::Tree;
                add_variants(tree ? cell.batches_far : cell.batches_near, species_meshes[s],
                             p.species[s]);
            }
            add(cell.batches_far, rock_mesh, p.rocks);
            add(cell.batches_far, log_mesh, p.logs);
            add(cell.batches_near, tuft_mesh, p.tufts);
            add(cell.batches_near, flower_mesh, p.flowers);
            add(cell.batches_near, bush_mesh, p.bushes);
            cell.tile_min_cover = tile_min_cover(canopy_texels, crowns.resolution(), cfg.size_m,
                                                 cell_origin);
            for (int tz = 0; tz < kTileSide; ++tz) {
                for (int tx = 0; tx < kTileSide; ++tx) {
                    const float f = floors.at(cx * kTileSide + tx, cz * kTileSide + tz);
                    cell.tile_floor[static_cast<std::size_t>(tile_morton(tx, tz))] = f;
                    cell.floor_y = std::min(cell.floor_y, f);
                }
            }
            cells_.push_back(std::move(cell));
        }
    }
}

VegRenderer::~VegRenderer() {
    if (canopy_texture_ != 0) {
        glDeleteTextures(1, &canopy_texture_);
    }
}

// RGBA16F con mipmaps: el terreno lejano lee el dosel por vértice con un LOD
// que crece con la distancia (sin centelleo de texeles sueltos).
void VegRenderer::upload_canopy(const std::vector<glm::vec4>& texels, int res) {
    glGenTextures(1, &canopy_texture_);
    glBindTexture(GL_TEXTURE_2D, canopy_texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, res, res, 0, GL_RGBA, GL_FLOAT,
                 texels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void VegRenderer::bind_canopy(int unit) const {
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    glBindTexture(GL_TEXTURE_2D, canopy_texture_);
    glActiveTexture(GL_TEXTURE0);
}

void VegRenderer::draw_cells(const render::Frustum& volume, Pass pass,
                             const glm::vec3& camera_pos, float max_distance, int lod_bias,
                             bool understory, DrawStats& stats) const {
    const glm::vec2 cam{camera_pos.x, camera_pos.z};
    // Margen de media diagonal de celda para no cortar lotes por el centro.
    const float far_cutoff = max_distance + kCellSize * 0.71f;

    commands_.clear();
    boxes_.clear();
    std::array<int, kTilesPerCell> far_lod{};
    std::array<int, kTilesPerCell> near_lod{};
    // Celdas de delante hacia atrás: a ras de suelo el dosel cercano tapa casi
    // todo y el descarte temprano por profundidad se ahorra el fragment de lo
    // que queda detrás.
    const bool shadow = pass == Pass::Shadow;
    const bool positions_only = pass != Pass::Color;
    const bool occludable = !shadow && occlusion_ != nullptr && occlusion_->valid();
    order_.clear();
    for (std::size_t c = 0; c < cells_.size(); ++c) {
        const Cell& cell = cells_[c];
        const float dist = glm::length(cam - cell.center);
        const bool needed = shadow
                                ? volume.intersects_caster(cell.aabb_min, cell.aabb_max, cell.floor_y)
                                : volume.intersects(cell.aabb_min, cell.aabb_max);
        if (dist <= far_cutoff && needed) {
            order_.emplace_back(distance_to_aabb(camera_pos, cell.aabb_min, cell.aabb_max), c);
        }
    }
    std::sort(order_.begin(), order_.end());
    for (const auto& [cell_distance, c] : order_) {
        const Cell& cell = cells_[c];
        // Por tesela: fuera si está vacía, si queda entera más allá del
        // desvanecido (sus instancias ya tienen escala 0 en el shader) o si no
        // hace falta en este pase. LOD por la distancia 3D a su caja: desde el
        // aire todo baja de nivel.
        for (int t = 0; t < kTilesPerCell; ++t) {
            const auto ti = static_cast<std::size_t>(t);
            const glm::vec3& lo = cell.tile_min[ti];
            const glm::vec3& hi = cell.tile_max[ti];
            const float d = distance_to_aabb(camera_pos, lo, hi);
            const bool tile_needed = shadow
                                         ? volume.intersects_caster(lo, hi, cell.tile_floor[ti])
                                         : volume.intersects(lo, hi);
            if (lo.x > hi.x || d > max_distance || !tile_needed) {
                far_lod[ti] = kTileCulled;
                near_lod[ti] = kTileCulled;
                continue;
            }
            far_lod[ti] = std::max(0, select_lod(d, kTreeLods) + lod_bias);
            // Sotobosque ya desvanecido en el shader (tapado por un dosel
            // cerrado o por debajo del píxel): fuera.
            const bool understory_gone =
                d > kUnderstoryFade.far_end
                || (cell.tile_min_cover[ti] >= kClosedCanopyCover && d > kUnderstoryFade.closed_end);
            near_lod[ti] = understory_gone
                               ? kTileCulled
                               : std::max(0, select_lod(d, kUnderstoryLods) + lod_bias);
        }
        emit_batches(cell, cell.batches_far, far_lod, occludable, positions_only,
                     stats.triangles);
        // Las matas las corta su desvanecido, tesela a tesela: un corte por
        // celda las hacía aparecer de golpe en bloques de 512 m.
        if (understory && cell_distance <= kUnderstoryFade.far_end) {
            const size_t before = stats.near_triangles;
            emit_batches(cell, cell.batches_near, near_lod, occludable, positions_only,
                         stats.near_triangles);
            stats.triangles += stats.near_triangles - before;
        }
    }
    // Un comando por tramo y una llamada glMultiDrawElementsIndirect por
    // pase; con recorte por oclusión, dos: la predicción y su corrección.
    stats.draws += commands_.size();
    if (occludable) {
        buffers_.draw(commands_, &boxes_, occlusion_);
    } else {
        buffers_.draw(commands_);
    }
}

// Un comando indirecto por tramo de teselas contiguas con el mismo LOD. Con
// `occludable`, además su caja para el recorte por oclusión (la unión de las
// teselas del tramo) y tramos que no cruzan bloques de teselas.
void VegRenderer::emit_batches(const Cell& cell, const std::vector<Batch>& batches,
                               const std::array<int, kTilesPerCell>& lods, bool occludable,
                               bool positions_only, size_t& triangles) const {
    for (const Batch& batch : batches) {
        const render::MeshLods& mesh = buffers_.mesh(batch.mesh);
        for_each_tile_run(
            lods.data(), batch.tile_start.data(),
            [&](int lod, unsigned first, unsigned count, int tile_begin, int tile_end) {
                const render::LodRange& r = mesh.lod(lod);
                // Profundidad (sombra o prepase): la lista soldada por posición.
                const GLuint n = positions_only ? r.shadow_index_count : r.index_count;
                commands_.push_back({n, count,
                                     positions_only ? r.shadow_first_index : r.first_index,
                                     r.base_vertex, batch.first_instance + first});
                triangles += static_cast<size_t>(n / 3) * count;
                if (!occludable) {
                    return;
                }
                glm::vec3 lo{1.0e9f};
                glm::vec3 hi{-1.0e9f};
                for (int t = tile_begin; t < tile_end; ++t) {
                    const auto ti = static_cast<std::size_t>(t);
                    if (cell.tile_min[ti].x <= cell.tile_max[ti].x) {
                        lo = glm::min(lo, cell.tile_min[ti]);
                        hi = glm::max(hi, cell.tile_max[ti]);
                    }
                }
                boxes_.emplace_back(lo, 0.0f);
                boxes_.emplace_back(hi, 0.0f);
            },
            occludable ? kOcclusionRunBlock : 0);
    }
}

void VegRenderer::draw(const render::Frustum& view, const glm::vec3& camera_pos,
                       float max_distance) const {
    draw_cells(view, Pass::Color, camera_pos, max_distance, 0, true, main_stats_);
}

void VegRenderer::draw_casters(const render::Frustum& light, const glm::vec3& camera_pos,
                               float max_distance, int lod_bias, bool understory) const {
    // Mismos cortes por distancia y LOD que draw(): solo proyecta lo que
    // existe en pantalla, con la misma silueta. Se recorta contra el volumen
    // del sol de la cascada (con su tramo de receptores), no contra el
    // frustum de la cámara: un árbol fuera de pantalla también sombrea lo
    // visible.
    draw_cells(light, Pass::Shadow, camera_pos, max_distance, lod_bias, understory, shadow_stats_);
}

} // namespace veg
