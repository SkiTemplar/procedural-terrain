#pragma once

#include <cstdint>

namespace fauna {

// Azar sin estado: mezcla de 32 bits (finalizador de MurmurHash3). La misma
// pareja (semilla, clave) da siempre el mismo valor, en cualquier orden.
[[nodiscard]] constexpr std::uint32_t mix(std::uint32_t seed, std::uint32_t key) noexcept {
    std::uint32_t h = seed ^ (key * 0x9E3779B9u + 0x7F4A7C15u + (seed << 6) + (seed >> 2));
    h = (h ^ (h >> 16)) * 0x85EBCA6Bu;
    h = (h ^ (h >> 13)) * 0xC2B2AE35u;
    return h ^ (h >> 16);
}

// Uniforme en [0, 1).
[[nodiscard]] constexpr float unit(std::uint32_t seed, std::uint32_t key) noexcept {
    return static_cast<float>(mix(seed, key) >> 8) / 16777216.0f;
}

// Uniforme en [lo, hi).
[[nodiscard]] constexpr float range(std::uint32_t seed, std::uint32_t key, float lo,
                                    float hi) noexcept {
    return lo + (hi - lo) * unit(seed, key);
}

} // namespace fauna
