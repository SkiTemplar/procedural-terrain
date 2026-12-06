#include "terrain/regolith_palette.h"

#include "terrain/mesher.h"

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
// Matiz del regolito: gris pardo de las fotos en color del Apolo; el basalto
// de mar, algo más frío.
constexpr glm::vec3 kHighlandTint{1.00f, 0.97f, 0.92f};
constexpr glm::vec3 kMareTint{0.96f, 0.96f, 0.97f};
constexpr float kMareTintAlbedo = 0.08f;     // por debajo, matiz de mar
constexpr float kHighlandTintAlbedo = 0.14f; // por encima, de tierras altas
// La roca de las paredes y los bloques del canchal están recién expuestos:
// sin la pátina oscura del regolito maduro.
constexpr float kRockLift = 1.18f;
constexpr float kScreeLift = 1.10f;
// Moteado del regolito (± fracción), en dos escalas (~4 m y ~30 m).
constexpr float kMottleFine = 0.03f;
constexpr float kMottleCoarse = 0.05f;
constexpr float kFaceJump = 0.03f;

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

glm::vec3 barren_ground(const TerrainData& data, Material m, float wx, float wz) {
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
    const glm::vec3 tint = glm::mix(kMareTint, kHighlandTint,
                                    glm::smoothstep(kMareTintAlbedo, kHighlandTintAlbedo,
                                                    albedo));
    return tint * (value * mottle);
}

glm::vec3 barren_face(glm::vec3 base, std::uint32_t id) {
    const float jump = 1.0f + kFaceJump * (face_hash01(id * 2u + 1u) - 0.5f);
    return glm::clamp(base * jump, glm::vec3{0.0f}, glm::vec3{1.0f});
}

} // namespace terrain
