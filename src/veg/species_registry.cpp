#include "veg/species_registry.h"

#include "veg/model_loader.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string_view>
#include <utility>

namespace veg {

namespace {

using terrain::Species;

constexpr glm::vec3 kBarkGrey{0.45f, 0.42f, 0.38f};
constexpr glm::vec3 kBirchBark{0.78f, 0.76f, 0.72f};
constexpr glm::vec3 kPalmBark{0.42f, 0.36f, 0.28f};
constexpr glm::vec3 kCactusGreen{0.34f, 0.46f, 0.30f};
constexpr int kColumnSides = 7;

// El follaje de los modelos procedurales es verde dominante; tronco y corteza
// no.
bool is_foliage(const glm::vec3& c) {
    return c.g > c.r && c.g > c.b;
}

ModelData stretched(ModelData m, const glm::vec3& s) {
    for (render::Vertex& v : m.vertices) {
        v.position *= s;
    }
    return m;
}

ModelData recolored(ModelData m, const glm::vec3& foliage_mult, const glm::vec3* bark) {
    for (render::Vertex& v : m.vertices) {
        if (is_foliage(v.color)) {
            v.color *= foliage_mult;
        } else if (bark != nullptr) {
            v.color = *bark;
        }
    }
    return m;
}

// Añade `src` escalado y desplazado a `out`.
void append(ModelData& out, const ModelData& src, const glm::vec3& scale,
            const glm::vec3& offset) {
    const auto base = static_cast<std::uint32_t>(out.vertices.size());
    for (render::Vertex v : src.vertices) {
        v.position = v.position * scale + offset;
        out.vertices.push_back(v);
    }
    for (const std::uint32_t i : src.indices) {
        out.indices.push_back(base + i);
    }
}

// Columna prismática con tapa superior (tronco, cactus columnar, tocón).
ModelData make_column(float r0, float r1, float height, const glm::vec3& color) {
    ModelData out;
    for (int i = 0; i < kColumnSides; ++i) {
        const float a = glm::two_pi<float>() * static_cast<float>(i) / kColumnSides;
        out.vertices.push_back({{r0 * std::cos(a), 0.0f, r0 * std::sin(a)}, color});
        out.vertices.push_back({{r1 * std::cos(a), height, r1 * std::sin(a)}, color * 1.08f});
    }
    for (int i = 0; i < kColumnSides; ++i) {
        const auto a0 = static_cast<std::uint32_t>(2 * i);
        const auto b0 = static_cast<std::uint32_t>(2 * ((i + 1) % kColumnSides));
        out.indices.insert(out.indices.end(), {a0, b0, a0 + 1, a0 + 1, b0, b0 + 1});
    }
    const auto top = static_cast<std::uint32_t>(out.vertices.size());
    out.vertices.push_back({{0.0f, height + 0.3f * r1, 0.0f}, color * 1.12f});
    for (int i = 0; i < kColumnSides; ++i) {
        const auto a1 = static_cast<std::uint32_t>(2 * i + 1);
        const auto b1 = static_cast<std::uint32_t>(2 * ((i + 1) % kColumnSides) + 1);
        out.indices.insert(out.indices.end(), {top, a1, b1});
    }
    return out;
}

// Árbol de copa en parasol sobre fuste alto (palmera, ceiba).
ModelData make_crowned_column(float r0, float r1, float height, const glm::vec3& bark,
                              const glm::vec3& crown_scale, const glm::vec3& foliage_mult) {
    ModelData out = make_column(r0, r1, height, bark);
    append(out, recolored(make_bush(), foliage_mult, nullptr), crown_scale,
           {0.0f, height - 0.3f * crown_scale.y, 0.0f});
    return out;
}

float model_height(const ModelData& m) {
    float top = 0.0f;
    for (const render::Vertex& v : m.vertices) {
        top = std::max(top, v.position.y);
    }
    return top;
}

// Nombre del fichero en assets/models/ para cada especie; el álamo de ribera
// reutiliza la malla del roble (mismo porte frondoso) con proporción propia.
std::string_view kit_asset_name(Species s) {
    if (s == Species::BroadleafCottonwood) {
        return "broadleaf_oak";
    }
    return terrain::species_info(s).name;
}

// Malla `name` del fichero ya leído, o nullptr si no la trae.
ModelData* find_mesh(ModelFileResult& file, const std::string& name) {
    for (NamedModel& m : file.meshes) {
        if (m.name == name) {
            return &m.data;
        }
    }
    return nullptr;
}

// Variantes del kit con sus niveles de detalle. LOD0 y LOD1 son obligatorios
// (si faltan, la especie usa el modelo procedural); el LOD2 es opcional y su
// ausencia no avisa: la variante se queda con dos niveles. Todos los niveles
// de una variante se escalan con el factor de su LOD0, así no cambian de
// tamaño al alternar.
std::vector<ModelLods> load_kit_or(Species species, ModelData fallback) {
    static const auto dir = find_models_directory(std::filesystem::current_path());
    if (!dir) {
        return {ModelLods{std::move(fallback)}};
    }
    const float ref_h = model_height(fallback);
    const std::string_view asset = kit_asset_name(species);
    ModelFileResult file = load_glb_file(species_model_path(*dir, asset));
    if (!file.ok()) {
        std::cerr << "AVISO: " << file.error << "; " << asset << " usa el modelo procedural\n";
        return {ModelLods{std::move(fallback)}};
    }
    std::vector<ModelLods> out;
    out.reserve(kModelVariants);
    for (int variant = 0; variant < kModelVariants; ++variant) {
        ModelLods lods;
        for (int lod = 0; lod < kMaxModelLods; ++lod) {
            const std::string name = model_name(asset, variant, lod);
            ModelData* mesh = find_mesh(file, name);
            if (mesh == nullptr && lod < kModelLods) {
                std::cerr << "AVISO: " << species_model_path(*dir, asset).string()
                          << " no contiene la malla " << name << "; " << asset
                          << " usa el modelo procedural\n";
                return {ModelLods{std::move(fallback)}};
            }
            if (mesh == nullptr) {
                break; // LOD opcional ausente
            }
            lods.push_back(std::move(*mesh));
        }
        const float top = model_height(lods.front());
        const float k = (ref_h > 0.0f && top > 0.0f) ? ref_h / top : 1.0f;
        for (ModelData& m : lods) {
            for (render::Vertex& v : m.vertices) {
                v.position *= k;
            }
        }
        match_lod_appearance(lods);
        out.push_back(std::move(lods));
    }
    return out;
}

SpeciesVisual conifer(Species s, ModelData model, float crown, const glm::vec3& foliage,
                      float scale) {
    return {.variants = load_kit_or(s, std::move(model)),
            .crown_radius_m = crown,
            .foliage = foliage,
            .scale = scale,
            .conifer = true};
}

SpeciesVisual broadleaf(Species s, ModelData model, float crown, const glm::vec3& foliage,
                        float scale, bool deciduous) {
    return {.variants = load_kit_or(s, std::move(model)),
            .crown_radius_m = crown,
            .foliage = foliage,
            .scale = scale,
            .deciduous = deciduous};
}

// Qué forma procedural sustituye a la malla del kit si falta el fichero.
enum class Stand : std::uint8_t { Tree, Clump, Trunk };

// Especies que solo necesitan datos: altura a escala 1 (la del kit se ajusta
// a ella; los árboles van a ~0,6 de su porte real, como el resto del mundo),
// copa y color para el dosel lejano y cómo las tiñe el clima.
struct SpeciesRow {
    Species species = Species::Boulder;
    Stand stand = Stand::Clump;
    float height_m = 1.0f;
    float crown_radius_m = 0.0f; // 0: no cuenta en el dosel lejano
    glm::vec3 foliage{0.3f, 0.5f, 0.2f};
    bool conifer = false;
    bool deciduous = false;
    // false: el color del modelo manda (flor, hierba seca, madera) y el tinte
    // de copa por clima no lo toca.
    bool living = true;
};

constexpr SpeciesRow kRows[] = {
    {Species::TropicalLiana, Stand::Clump, 12.3f, 0.0f, {0.16f, 0.34f, 0.12f}, false, false, false},
    {Species::TropicalStrangler, Stand::Tree, 17.0f, 5.2f, {0.13f, 0.30f, 0.11f}},
    {Species::TropicalAcai, Stand::Tree, 11.0f, 2.4f, {0.22f, 0.42f, 0.13f}},
    {Species::TropicalWalkingPalm, Stand::Tree, 10.0f, 2.2f, {0.20f, 0.40f, 0.13f}},
    {Species::TropicalTreefern, Stand::Clump, 4.4f, 0.0f, {0.17f, 0.42f, 0.13f}},
    {Species::TropicalHeliconia, Stand::Clump, 2.7f, 0.0f, {0.20f, 0.45f, 0.13f}, false, false, false},
    {Species::TropicalAroid, Stand::Clump, 1.35f, 0.0f, {0.12f, 0.34f, 0.12f}, true},
    {Species::TropicalBamboo, Stand::Tree, 9.5f, 2.8f, {0.32f, 0.46f, 0.15f}},
    {Species::TropicalDeadfall, Stand::Trunk, 1.4f, 0.0f, {0.25f, 0.28f, 0.14f}, false, false, false},
    {Species::TropicalWaterlily, Stand::Clump, 0.30f, 0.0f, {0.20f, 0.42f, 0.14f}, false, false, false},
    {Species::AtlanticWindpine, Stand::Tree, 6.2f, 2.4f, {0.17f, 0.33f, 0.17f}, true},
    {Species::AtlanticBeech, Stand::Tree, 11.5f, 3.6f, {0.27f, 0.48f, 0.18f}, false, true},
    {Species::AtlanticWillow, Stand::Tree, 6.0f, 2.8f, {0.34f, 0.46f, 0.26f}, false, true},
    {Species::AtlanticHazel, Stand::Clump, 3.2f, 0.0f, {0.28f, 0.48f, 0.18f}, false, true},
    {Species::AtlanticGorse, Stand::Clump, 1.2f, 0.0f, {0.30f, 0.38f, 0.12f}, false, false, false},
    {Species::AtlanticHeather, Stand::Clump, 0.50f, 0.0f, {0.42f, 0.26f, 0.36f}, false, false, false},
    {Species::AtlanticBracken, Stand::Clump, 0.95f, 0.0f, {0.28f, 0.44f, 0.16f}, false, true},
    {Species::AtlanticMarram, Stand::Clump, 0.80f, 0.0f, {0.50f, 0.54f, 0.32f}, false, false, false},
    {Species::AtlanticReed, Stand::Clump, 1.9f, 0.0f, {0.44f, 0.48f, 0.26f}, false, false, false},
    {Species::AtlanticDriftwood, Stand::Trunk, 0.70f, 0.0f, {0.55f, 0.52f, 0.47f}, false, false, false},
    {Species::AtlanticDeadfall, Stand::Trunk, 1.3f, 0.0f, {0.30f, 0.30f, 0.18f}, false, false, false},
};

ModelData stand_in(const SpeciesRow& row) {
    ModelData base = row.stand == Stand::Tree    ? make_broadleaf()
                   : row.stand == Stand::Trunk ? make_log()
                                               : make_bush();
    const float k = row.height_m / std::max(model_height(base), 1e-3f);
    // El tronco tumbado conserva su largo; árbol y mata escalan enteros.
    return stretched(std::move(base), row.stand == Stand::Trunk ? glm::vec3{1.0f, k, 1.0f}
                                                                : glm::vec3{k});
}

SpeciesVisual from_row(const SpeciesRow& row) {
    return {.variants = load_kit_or(row.species, stand_in(row)),
            .crown_radius_m = row.crown_radius_m,
            .foliage = row.foliage,
            .conifer = row.conifer,
            .deciduous = row.deciduous,
            .living = row.living};
}

SpeciesVisual look_of(Species species) {
    for (const SpeciesRow& row : kRows) {
        if (row.species == species) {
            return from_row(row);
        }
    }
    const glm::vec3 pine_foliage = kPineFoliage * 1.06f;
    const glm::vec3 bush_foliage = kLeafFoliage * 0.9f;
    switch (species) {
        case Species::ConiferPine:
            return conifer(species, make_pine(), kPineCrownRadiusM, pine_foliage, 1.0f);
        case Species::ConiferSpruce: {
            const glm::vec3 tint{0.85f, 0.92f, 1.0f};
            return conifer(species,
                           recolored(stretched(make_pine(), {0.72f, 1.3f, 0.72f}), tint, nullptr),
                           kPineCrownRadiusM * 0.72f, pine_foliage * tint, 1.05f);
        }
        case Species::BroadleafOak:
            return broadleaf(species, make_broadleaf(), kLeafCrownRadiusM, kLeafFoliage, 1.0f, true);
        case Species::BroadleafBirch: {
            const glm::vec3 tint{1.12f, 1.08f, 0.85f};
            return broadleaf(
                species,
                recolored(stretched(make_broadleaf(), {0.65f, 1.2f, 0.65f}), tint, &kBirchBark),
                kLeafCrownRadiusM * 0.65f, kLeafFoliage * tint, 0.95f, true);
        }
        case Species::BroadleafCottonwood: {
            const glm::vec3 tint{1.05f, 1.12f, 0.90f};
            return broadleaf(species,
                             recolored(stretched(make_broadleaf(), {1.2f, 1.3f, 1.2f}), tint, nullptr),
                             kLeafCrownRadiusM * 1.2f, kLeafFoliage * tint, 1.0f, true);
        }
        case Species::Juniper: {
            const glm::vec3 tint{0.85f, 0.72f, 0.95f};
            return conifer(species,
                           recolored(stretched(make_bush(), {2.0f, 3.6f, 2.0f}), tint, nullptr),
                           1.4f, bush_foliage * tint, 0.9f);
        }
        case Species::ShrubSage: {
            const glm::vec3 tint{1.85f, 1.22f, 2.2f};
            return conifer(species,
                           recolored(stretched(make_bush(), {1.0f, 0.75f, 1.0f}), tint, nullptr),
                           0.7f, bush_foliage * tint, 0.9f);
        }
        case Species::CactusSaguaro:
            return conifer(species, make_column(0.32f, 0.26f, 7.5f, kCactusGreen), 0.4f,
                           kCactusGreen, 1.0f);
        case Species::Palm: {
            const glm::vec3 tint{0.95f, 1.05f, 0.85f};
            return broadleaf(
                species,
                make_crowned_column(0.22f, 0.16f, 7.0f, kPalmBark, {3.0f, 0.9f, 3.0f}, tint),
                2.1f, bush_foliage * tint, 1.0f, false);
        }
        case Species::TropicalKapok: {
            // Emergente: asoma por encima del dosel (~15 m a escala 1).
            const glm::vec3 tint{0.75f, 0.85f, 0.75f};
            return broadleaf(
                species,
                make_crowned_column(0.9f, 0.6f, 18.0f, kBarkGrey, {10.0f, 4.5f, 10.0f}, tint),
                8.0f, bush_foliage * tint, 1.0f, false);
        }
        case Species::TropicalUnderstory: {
            const glm::vec3 tint{0.7f, 0.95f, 0.7f};
            return broadleaf(species,
                             recolored(stretched(make_bush(), {1.6f, 1.8f, 1.6f}), tint, nullptr),
                             1.1f, bush_foliage * tint, 1.0f, false);
        }
        case Species::TropicalCanopy: {
            const glm::vec3 tint{0.8f, 0.95f, 0.7f};
            return broadleaf(
                species,
                recolored(stretched(make_broadleaf(), {1.6f, 2.2f, 1.6f}), tint, nullptr),
                6.0f, bush_foliage * tint, 1.0f, false);
        }
        case Species::TropicalIpe: {
            const glm::vec3 bloom{0.74f, 0.52f, 0.40f};
            return broadleaf(
                species,
                recolored(stretched(make_broadleaf(), {1.3f, 1.8f, 1.3f}), {2.4f, 1.2f, 1.2f},
                          nullptr),
                4.5f, bloom, 1.0f, false);
        }
        case Species::TropicalFern: {
            const glm::vec3 tint{0.6f, 0.9f, 0.55f};
            return conifer(species,
                           recolored(stretched(make_bush(), {1.6f, 0.9f, 1.6f}), tint, nullptr),
                           0.9f, bush_foliage * tint, 0.9f);
        }
        case Species::DeadSnag:
            return {.variants = load_kit_or(species, make_column(0.2f, 0.12f, 6.0f, kBarkGrey)),
                    .crown_radius_m = 0.3f,
                    .foliage = kBarkGrey,
                    .living = false};
        case Species::Boulder:
            return {.variants = load_kit_or(species, stretched(make_rock(), {1.5f, 1.1f, 1.5f})),
                    .crown_radius_m = 0.0f,
                    .foliage = kBarkGrey,
                    .living = false};
        default:
            break; // con fila en kRows
    }
    return conifer(Species::ConiferPine, make_pine(), kPineCrownRadiusM, pine_foliage, 1.0f);
}

} // namespace

SpeciesVisual species_visual(Species species) {
    SpeciesVisual look = look_of(species);
    look.height_m = model_height(look.variants.front().front());
    return look;
}

} // namespace veg
