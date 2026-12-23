#include "terrain/regolith_palette.h"

#include "terrain/value_noise.h"
#include "terrain/strata.h"
#include "terrain/world_recipe.h"

#include <algorithm>
#include <cmath>

namespace terrain {

namespace {

// Albedo normal → valor de pantalla: exposición de fotografía lunar (las
// tierras altas maduras, A ≈ 0.16, quedan en gris medio; el mar, A ≈ 0.075,
// netamente más oscuro; la eyecta fresca, casi blanca).
constexpr float kAlbedoGain = 2.6f;
constexpr float kAlbedoOffset = 0.08f;
constexpr float kMaxValue = 0.90f;
constexpr float kFallbackAlbedo = 0.16f;
// El matiz del regolito lo fija la receta del mundo (WorldRecipe::regolith).
// La roca de las paredes y los bloques del canchal están recién expuestos:
// sin la pátina oscura del regolito maduro.
constexpr float kRockLift = 1.18f;
constexpr float kScreeLift = 1.10f;
// Moteado del regolito (± fracción), en dos escalas (~4 m y ~30 m).
constexpr float kMottleFine = 0.03f;
constexpr float kMottleCoarse = 0.05f;
constexpr float kFaceJump = 0.03f;

// Parte de regolito que el canchal de un mundo estratificado mezcla con el
// color de su pared de origen.
constexpr float kScreeRegolithMix = 0.45f;

float albedo_at(const TerrainData& data, float wx, float wz) {
    const int r = data.albedo_res;
    const auto& field = data.surface_albedo;
    if (r < 2 || field.size() != static_cast<size_t>(r) * static_cast<size_t>(r)) {
        return kFallbackAlbedo;
    }
    const float size = data.height.size();
    const float span = static_cast<float>(r - 1);
    const float fx = std::clamp((wx / size + 0.5f) * span, 0.0f, span);
    const float fz = std::clamp((wz / size + 0.5f) * span, 0.0f, span);
    const int x0 = std::min(static_cast<int>(fx), r - 2);
    const int z0 = std::min(static_cast<int>(fz), r - 2);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    const auto at = [&](int x, int z) {
        return field[static_cast<size_t>(z) * static_cast<size_t>(r) + static_cast<size_t>(x)];
    };
    return std::lerp(std::lerp(at(x0, z0), at(x0 + 1, z0), tx),
                     std::lerp(at(x0, z0 + 1), at(x0 + 1, z0 + 1), tx), tz);
}

float face_hash01(std::uint32_t h) {
    h ^= h >> 16u;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13u;
    h *= 0xC2B2AE35u;
    h ^= h >> 16u;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

} // namespace

glm::vec3 barren_ground(const TerrainData& data, Material m, float wx, float wz, float y) {
    const RegolithColor& color = recipe_for(data.config.world).regolith;
    const float albedo = albedo_at(data, wx, wz);
    float value = std::min(kAlbedoOffset + kAlbedoGain * albedo, kMaxValue);
    if (m == Material::Rock) {
        value = std::min(value * kRockLift, kMaxValue);
    } else if (m == Material::Gravel) {
        value = std::min(value * kScreeLift, kMaxValue);
    }
    const float mottle = 1.0f
        + kMottleFine * (2.0f * value_noise(wx * 0.25f, wz * 0.25f) - 1.0f)
        + kMottleCoarse * (2.0f * value_noise(wx * 0.033f + 7.0f, wz * 0.033f - 3.0f) - 1.0f);
    const glm::vec3 dark{color.dark_tint[0], color.dark_tint[1], color.dark_tint[2]};
    const glm::vec3 bright{color.bright_tint[0], color.bright_tint[1], color.bright_tint[2]};
    const glm::vec3 tint = glm::mix(dark, bright,
                                    glm::smoothstep(color.dark_albedo, color.bright_albedo,
                                                    albedo));
    const glm::vec3 regolith = tint * (value * mottle);
    if (m == Material::Sand || data.strata.empty()) {
        return regolith;
    }
    const float fine = 2.0f * value_noise(wx * 0.25f, wz * 0.25f) - 1.0f;
    const glm::vec3 rock = strata_color(data.strata, y, wx, wz, data.height.size())
                         * (1.0f + kMottleFine * fine);
    return m == Material::Rock ? rock : glm::mix(rock, regolith, kScreeRegolithMix);
}

float barren_strata_share(const TerrainData& data, Material m) {
    if (m == Material::Sand || data.strata.empty()) {
        return 0.0f;
    }
    return m == Material::Rock ? 1.0f : 1.0f - kScreeRegolithMix;
}

glm::vec3 barren_face(glm::vec3 base, std::uint32_t id) {
    const float jump = 1.0f + kFaceJump * (face_hash01(id * 2u + 1u) - 0.5f);
    return glm::clamp(base * jump, glm::vec3{0.0f}, glm::vec3{1.0f});
}

} // namespace terrain
