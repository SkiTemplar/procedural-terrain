#include "terrain/strata.h"

#include "terrain/heightfield.h"

#include <algorithm>
#include <cmath>
#include <execution>
#include <numeric>

namespace terrain {

namespace {

// Semiancho (m) del contacto entre capas en el color: un plano de
// estratificación es neto, pero la faceta del terreno lo cruza en diagonal y
// la cara entera tomaría el color de un solo vértice.
constexpr float kContactBlendM = 3.0f;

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
    return 0.375f * color(depth) + 0.25f * pair(kContactBlendM)
         + 0.0625f * pair(2.0f * kContactBlendM);
}

} // namespace terrain
