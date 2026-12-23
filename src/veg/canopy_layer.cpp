#include "veg/canopy_layer.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace veg {

CanopyAccumulator::CanopyAccumulator(float size_m, int resolution)
    : size_m_(std::max(size_m, 1.0f)),
      resolution_(std::max(resolution, 1)),
      sum_(static_cast<size_t>(resolution_) * static_cast<size_t>(resolution_),
           glm::vec4{0.0f}) {}

void CanopyAccumulator::add(float wx, float wz, float crown_radius_m,
                            const glm::vec3& color) {
    const float scale = static_cast<float>(resolution_) / size_m_;
    const float fx = (wx + size_m_ * 0.5f) * scale;
    const float fz = (wz + size_m_ * 0.5f) * scale;
    if (fx < 0.0f || fz < 0.0f || fx >= static_cast<float>(resolution_)
        || fz >= static_cast<float>(resolution_)) {
        return;
    }
    const float area = 3.14159265f * crown_radius_m * crown_radius_m;
    const size_t i = static_cast<size_t>(fz) * static_cast<size_t>(resolution_)
                   + static_cast<size_t>(fx);
    sum_[i] += glm::vec4{color * area, area};
}

std::vector<glm::vec4> CanopyAccumulator::resolve() const {
    const float texel = size_m_ / static_cast<float>(resolution_);
    const float inv_texel_area = 1.0f / (texel * texel);
    std::vector<glm::vec4> out(sum_.size(), glm::vec4{0.0f});
    for (size_t i = 0; i < sum_.size(); ++i) {
        const glm::vec4& s = sum_[i];
        if (s.w <= 0.0f) {
            continue;
        }
        out[i] = glm::vec4{glm::vec3{s} / s.w, std::min(s.w * inv_texel_area, kMaxCrownLayers)};
    }
    fill_empty_colors(out);
    return out;
}

// Pirámide de sumas de copas: el texel vacío toma el color medio del primer
// nivel cuyo bloque contiene alguna.
void CanopyAccumulator::fill_empty_colors(std::vector<glm::vec4>& texels) const {
    std::vector<std::vector<glm::vec4>> levels;
    std::vector<int> sizes;
    const std::vector<glm::vec4>* fine = &sum_;
    for (int n = resolution_; n > 1;) {
        const int half = (n + 1) / 2;
        std::vector<glm::vec4> coarse(static_cast<size_t>(half) * static_cast<size_t>(half),
                                      glm::vec4{0.0f});
        for (int z = 0; z < n; ++z) {
            for (int x = 0; x < n; ++x) {
                coarse[static_cast<size_t>(z / 2) * static_cast<size_t>(half)
                       + static_cast<size_t>(x / 2)] +=
                    (*fine)[static_cast<size_t>(z) * static_cast<size_t>(n)
                            + static_cast<size_t>(x)];
            }
        }
        levels.push_back(std::move(coarse));
        sizes.push_back(half);
        fine = &levels.back();
        n = half;
    }
    for (size_t i = 0; i < texels.size(); ++i) {
        if (sum_[i].w > 0.0f) {
            continue;
        }
        size_t x = i % static_cast<size_t>(resolution_);
        size_t z = i / static_cast<size_t>(resolution_);
        for (size_t l = 0; l < levels.size(); ++l) {
            x /= 2;
            z /= 2;
            const glm::vec4& s = levels[l][z * static_cast<size_t>(sizes[l]) + x];
            if (s.w > 0.0f) {
                texels[i] = glm::vec4{glm::vec3{s} / s.w, 0.0f};
                break;
            }
        }
    }
}

} // namespace veg
