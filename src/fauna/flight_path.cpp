#include "fauna/flight_path.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace fauna {

namespace {

constexpr int kArcSamplesPerSpan = 12;

struct Span {
    std::array<std::size_t, 4> index;
    float t;
};

Span locate(double u, std::size_t count) {
    const double n = static_cast<double>(count);
    u -= std::floor(u / n) * n;
    const auto i = std::min(static_cast<std::size_t>(u), count - 1);
    return {{(i + count - 1) % count, i, (i + 1) % count, (i + 2) % count},
            static_cast<float>(u - static_cast<double>(i))};
}

} // namespace

FlightPath::FlightPath(std::vector<glm::vec3> control) : control_(std::move(control)) {
    if (control_.size() < 4) {
        control_.clear();
        return;
    }
    const std::size_t n = control_.size() * kArcSamplesPerSpan;
    arc_.reserve(n + 1);
    arc_.push_back(0.0);
    glm::vec3 prev = point(0.0);
    for (std::size_t k = 1; k <= n; ++k) {
        const glm::vec3 p = point(static_cast<double>(k) / kArcSamplesPerSpan);
        arc_.push_back(arc_.back() + static_cast<double>(glm::length(p - prev)));
        prev = p;
    }
    if (arc_.back() <= 0.0) {
        control_.clear();
        arc_.clear();
    }
}

glm::vec3 FlightPath::point(double u) const {
    const Span s = locate(u, control_.size());
    const float t = s.t;
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (control_[s.index[0]] * (1.0f - 3.0f * t + 3.0f * t2 - t3)
            + control_[s.index[1]] * (4.0f - 6.0f * t2 + 3.0f * t3)
            + control_[s.index[2]] * (1.0f + 3.0f * t + 3.0f * t2 - 3.0f * t3)
            + control_[s.index[3]] * t3) / 6.0f;
}

glm::vec3 FlightPath::tangent(double u) const {
    const Span s = locate(u, control_.size());
    const float t = s.t;
    const float t2 = t * t;
    return control_[s.index[0]] * (-0.5f + t - 0.5f * t2)
         + control_[s.index[1]] * (-2.0f * t + 1.5f * t2)
         + control_[s.index[2]] * (0.5f + t - 1.5f * t2) + control_[s.index[3]] * (0.5f * t2);
}

FlightPath::Sample FlightPath::at(double s) const {
    if (control_.empty()) {
        return {};
    }
    const double total = arc_.back();
    s -= std::floor(s / total) * total;
    const auto hi = std::clamp<std::ptrdiff_t>(
        std::upper_bound(arc_.begin(), arc_.end(), s) - arc_.begin(), 1,
        static_cast<std::ptrdiff_t>(arc_.size()) - 1);
    const double a = arc_[static_cast<std::size_t>(hi - 1)];
    const double b = arc_[static_cast<std::size_t>(hi)];
    const double frac = b > a ? (s - a) / (b - a) : 0.0;
    const double u = (static_cast<double>(hi - 1) + frac) / kArcSamplesPerSpan;
    const glm::vec3 d = tangent(u);
    const float flat = std::sqrt(d.x * d.x + d.z * d.z);
    Sample out;
    out.position = point(u);
    if (flat > 1e-6f) {
        out.right = {-d.z / flat, 0.0f, d.x / flat};
    }
    return out;
}

} // namespace fauna
