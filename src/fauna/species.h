#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace fauna {

enum class Species : std::uint8_t {
    Macaw,      // guacamayo: parejas y grupos sobre el dosel
    Vulture,    // urubú: planea en térmicas
    Heron,      // garza: vuelo bajo por ríos y lagos
    Morpho,     // mariposa azul: claros y orillas de la selva
    Gull,       // gaviota: playas, acantilados y rompiente
    Shearwater, // pardela: rasa el mar abierto
};
inline constexpr std::size_t kSpeciesCount = static_cast<std::size_t>(Species::Shearwater) + 1;

// Anatomía y vuelo de cada especie. `span_m`, `shoulder` y `elbow` son el
// contrato con tools/blender/kit_fauna.py: el shader dobla la malla en esas
// cotas (fracción de la semienvergadura).
struct SpeciesTraits {
    std::string_view asset;   // assets/models/fauna/<asset>.glb, malla <asset>
    float span_m = 1.0f;
    float shoulder = 0.1f;
    float elbow = 0.45f;
    float speed_mps = 10.0f;
    float beat_hz = 3.0f;       // frecuencia media del aleteo
    float beat_rad = 0.5f;      // semiamplitud del brazo
    float glide_arm_rad = 0.1f; // diedro del brazo y de la mano al planear
    float glide_hand_rad = 0.0f;
    float beat_share = 1.0f;    // fracción del tiempo batiendo (el resto planea)
    float draw_distance_m = 1500.0f;
};

inline constexpr std::array<SpeciesTraits, kSpeciesCount> kSpeciesTraits{{
    {.asset = "fauna_macaw", .span_m = 1.10f, .shoulder = 0.10f, .elbow = 0.46f,
     .speed_mps = 14.0f, .beat_hz = 4.2f, .beat_rad = 0.62f, .glide_arm_rad = 0.10f,
     .glide_hand_rad = -0.10f, .beat_share = 0.88f, .draw_distance_m = 1600.0f},
    {.asset = "fauna_vulture", .span_m = 1.60f, .shoulder = 0.10f, .elbow = 0.48f,
     .speed_mps = 9.5f, .beat_hz = 2.8f, .beat_rad = 0.45f, .glide_arm_rad = 0.10f,
     .glide_hand_rad = 0.16f, .beat_share = 0.06f, .draw_distance_m = 1900.0f},
    {.asset = "fauna_heron", .span_m = 1.60f, .shoulder = 0.08f, .elbow = 0.45f,
     .speed_mps = 9.0f, .beat_hz = 2.2f, .beat_rad = 0.58f, .glide_arm_rad = 0.12f,
     .glide_hand_rad = -0.22f, .beat_share = 0.85f, .draw_distance_m = 1700.0f},
    {.asset = "fauna_morpho", .span_m = 0.16f, .shoulder = 0.06f, .elbow = 0.50f,
     .speed_mps = 1.8f, .beat_hz = 4.5f, .beat_rad = 1.05f, .glide_arm_rad = 0.22f,
     .glide_hand_rad = 0.22f, .beat_share = 0.80f, .draw_distance_m = 60.0f},
    {.asset = "fauna_gull", .span_m = 1.30f, .shoulder = 0.09f, .elbow = 0.42f,
     .speed_mps = 10.5f, .beat_hz = 2.7f, .beat_rad = 0.52f, .glide_arm_rad = 0.20f,
     .glide_hand_rad = -0.14f, .beat_share = 0.45f, .draw_distance_m = 1600.0f},
    {.asset = "fauna_shearwater", .span_m = 1.10f, .shoulder = 0.09f, .elbow = 0.40f,
     .speed_mps = 13.0f, .beat_hz = 3.8f, .beat_rad = 0.34f, .glide_arm_rad = 0.03f,
     .glide_hand_rad = -0.08f, .beat_share = 0.28f, .draw_distance_m = 1600.0f},
}};

[[nodiscard]] constexpr const SpeciesTraits& traits(Species s) noexcept {
    return kSpeciesTraits[static_cast<std::size_t>(s)];
}

} // namespace fauna
