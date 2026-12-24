#include "terrain/strata.h"

#include "terrain/heightfield.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <execution>
#include <numeric>

namespace terrain {

namespace {

// Semiancho (m) del contacto entre capas en el color: un plano de
// estratificación es neto, pero la faceta del terreno lo cruza en diagonal y
// la cara entera tomaría el color de un solo vértice.
constexpr float kContactBlendM = 3.0f;
// Transición (m) entre dos bancos de la misma capa.
constexpr float kBedBlendM = 0.5f;
// Resistencia relativa entre la que una capa pasa de talud a cantil.
constexpr float kMassiveLo = 1.8f;
constexpr float kMassiveHi = 2.8f;

// Azar por banco en [-1, 1].
float bed_hash(int bed, std::size_t layer) {
    std::uint32_t h = static_cast<std::uint32_t>(bed) * 374761393u
                    + static_cast<std::uint32_t>(layer) * 668265263u + 97u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= h >> 16u;
    return static_cast<float>(h & 0xFFFFu) / 32767.5f - 1.0f;
}

// Valor del banco que cae a `depth`: los contactos se desplazan al azar hasta
// un tercio de banco, así que no hay dos del mismo espesor.
float bed_value(float depth, float bed_m, std::size_t layer) {
    const auto contact = [&](int k) {
        return (static_cast<float>(k) + 0.33f * bed_hash(k, layer + 31u)) * bed_m;
    };
    int k = static_cast<int>(std::floor(depth / bed_m));
    if (depth < contact(k)) {
        --k;
    } else if (depth >= contact(k + 1)) {
        ++k;
    }
    const float blend = std::min(kBedBlendM, 0.25f * bed_m);
    const float t = std::clamp((contact(k + 1) - depth) / blend, 0.0f, 1.0f);
    return std::lerp(bed_hash(k + 1, layer), bed_hash(k, layer), t);
}

} // namespace

std::size_t Stratigraphy::layer_at_depth(float depth_m) const noexcept {
    float base = 0.0f;
    for (std::size_t k = 0; k + 1 < layers.size(); ++k) {
        base += layers[k].thickness_m;
        if (depth_m < base) {
            return k;
        }
    }
    return layers.empty() ? 0 : layers.size() - 1;
}

float Stratigraphy::top_at(float wx, float wz, float size_m) const noexcept {
    if (res < 2 || top_m.size() != static_cast<std::size_t>(res) * static_cast<std::size_t>(res)) {
        return 0.0f;
    }
    const float span = static_cast<float>(res - 1);
    const float fx = std::clamp((wx / size_m + 0.5f) * span, 0.0f, span);
    const float fz = std::clamp((wz / size_m + 0.5f) * span, 0.0f, span);
    const int x0 = std::min(static_cast<int>(fx), res - 2);
    const int z0 = std::min(static_cast<int>(fz), res - 2);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    const auto at = [&](int x, int z) {
        return top_m[static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                     + static_cast<std::size_t>(x)];
    };
    const float top = std::lerp(at(x0, z0), at(x0 + 1, z0), tx);
    const float bot = std::lerp(at(x0, z0 + 1), at(x0 + 1, z0 + 1), tx);
    return std::lerp(top, bot, tz);
}

OutcropFields outcrop_fields(const Stratigraphy& strata, const Heightfield& hf) {
    OutcropFields out;
    if (strata.empty()) {
        return out;
    }
    const int res = hf.resolution();
    const std::size_t n = hf.data().size();
    out.lith.resize(n);
    out.strength.resize(n);
    std::vector<int> rows(static_cast<std::size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                                + static_cast<std::size_t>(x);
            const float top = strata.top_at(hf.world_x(x), hf.world_z(z), hf.size());
            const Stratum& s = strata.layers[strata.layer_at_depth(top - hf.data()[i])];
            out.lith[i] = s.lith;
            out.strength[i] = s.strength;
        }
    });
    return out;
}

glm::vec3 strata_color(const Stratigraphy& strata, float y, float wx, float wz,
                       float size_m) {
    return strata_color_at_depth(strata, strata.top_at(wx, wz, size_m) - y);
}

glm::vec3 strata_color_at_depth(const Stratigraphy& strata, float depth) {
    if (strata.empty()) {
        return glm::vec3{0.5f};
    }
    const auto color = [&](float d) { return strata.layers[strata.layer_at_depth(d)].color; };
    // Binomial de cinco lecturas (±2 semianchos).
    const auto pair = [&](float d) { return color(depth - d) + color(depth + d); };
    const glm::vec3 base = 0.375f * color(depth) + 0.25f * pair(kContactBlendM)
                         + 0.0625f * pair(2.0f * kContactBlendM);
    const std::size_t k = strata.layer_at_depth(depth);
    const Stratum& layer = strata.layers[k];
    if (layer.bed_m <= 0.0f) {
        return base;
    }
    // Bancos y, dentro de ellos, láminas de un cuarto de su espesor. El banco
    // arcilloso, más oscuro, es también más rojo.
    const float v = layer.bed_contrast * (0.72f * bed_value(depth, layer.bed_m, k)
                                          + 0.28f * bed_value(depth, 0.27f * layer.bed_m, k + 7u));
    return base * (glm::vec3{1.0f} + v * glm::vec3{0.80f, 1.0f, 1.15f});
}

float strata_massive_at_depth(const Stratigraphy& strata, float depth) {
    if (strata.empty()) {
        return 0.0f;
    }
    const float s = strata.layers[strata.layer_at_depth(depth)].strength;
    return std::clamp((s - kMassiveLo) / (kMassiveHi - kMassiveLo), 0.0f, 1.0f);
}

} // namespace terrain
