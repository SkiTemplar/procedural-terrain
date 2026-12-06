#include "terrain/meander.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace terrain::meander {

namespace {

// Desplazamiento máximo de un nodo en un paso, en fracción del espaciado: un
// paso explícito mayor cruza la curva vecina y rompe la polilínea.
constexpr float kMaxStepFraction = 0.25f;
// Suavizado laplaciano del empalme de una corta: el cauce nuevo atraviesa el
// cuello en línea recta y el quiebro de los dos extremos no es una curva que
// el flujo vaya a sostener.
constexpr int kJoinSmoothNodes = 3;
constexpr int kJoinSmoothPasses = 3;

float cross2(glm::vec2 a, glm::vec2 b) {
    return a.x * b.y - a.y * b.x;
}

std::vector<float> cumulative_arc(const std::vector<glm::vec2>& axis) {
    std::vector<float> s(axis.size(), 0.0f);
    for (std::size_t i = 1; i < axis.size(); ++i) {
        s[i] = s[i - 1] + glm::length(axis[i] - axis[i - 1]);
    }
    return s;
}

glm::vec2 catmull_rom(glm::vec2 p0, glm::vec2 p1, glm::vec2 p2, glm::vec2 p3, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                   + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

// Tangente unitaria por diferencias centradas.
glm::vec2 tangent_at(const std::vector<glm::vec2>& axis, std::size_t i) {
    const std::size_t a = i == 0 ? 0 : i - 1;
    const std::size_t b = std::min(i + 1, axis.size() - 1);
    const glm::vec2 d = axis[b] - axis[a];
    const float len = glm::length(d);
    return len > 0.0f ? d / len : glm::vec2{1.0f, 0.0f};
}

void smooth_join(std::vector<glm::vec2>& axis, std::size_t join, int fixed) {
    const auto lo = static_cast<std::ptrdiff_t>(std::max<std::ptrdiff_t>(
        static_cast<std::ptrdiff_t>(join) - kJoinSmoothNodes, fixed));
    const auto hi = std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(join) + kJoinSmoothNodes,
                                             static_cast<std::ptrdiff_t>(axis.size()) - 1 - fixed);
    for (int pass = 0; pass < kJoinSmoothPasses; ++pass) {
        for (std::ptrdiff_t k = lo; k <= hi; ++k) {
            const auto i = static_cast<std::size_t>(k);
            axis[i] = 0.5f * axis[i] + 0.25f * (axis[i - 1] + axis[i + 1]);
        }
    }
}

// Rejilla de cubos para buscar vecinos a menos de `cell` metros.
struct NodeHash {
    glm::vec2 origin{0.0f};
    float cell = 1.0f;
    int nx = 1;
    int nz = 1;
    std::vector<std::size_t> start; // inicio del cubo en `nodes` (nx·nz + 1)
    std::vector<std::size_t> nodes;

    NodeHash(const std::vector<glm::vec2>& axis, float cell_m) : cell(cell_m) {
        glm::vec2 lo = axis.front();
        glm::vec2 hi = axis.front();
        for (const glm::vec2 p : axis) {
            lo = glm::min(lo, p);
            hi = glm::max(hi, p);
        }
        origin = lo;
        nx = static_cast<int>((hi.x - lo.x) / cell) + 1;
        nz = static_cast<int>((hi.y - lo.y) / cell) + 1;
        start.assign(static_cast<std::size_t>(nx) * static_cast<std::size_t>(nz) + 1, 0);
        std::vector<std::size_t> key(axis.size());
        for (std::size_t i = 0; i < axis.size(); ++i) {
            key[i] = bucket(cell_of(axis[i]));
            ++start[key[i] + 1];
        }
        for (std::size_t b = 1; b < start.size(); ++b) {
            start[b] += start[b - 1];
        }
        nodes.resize(axis.size());
        std::vector<std::size_t> fill(start.begin(), start.end() - 1);
        for (std::size_t i = 0; i < axis.size(); ++i) {
            nodes[fill[key[i]]++] = i;
        }
    }

    [[nodiscard]] glm::ivec2 cell_of(glm::vec2 p) const {
        return {std::clamp(static_cast<int>((p.x - origin.x) / cell), 0, nx - 1),
                std::clamp(static_cast<int>((p.y - origin.y) / cell), 0, nz - 1)};
    }
    [[nodiscard]] std::size_t bucket(glm::ivec2 c) const {
        return static_cast<std::size_t>(c.y) * static_cast<std::size_t>(nx)
             + static_cast<std::size_t>(c.x);
    }
};

// Busca la primera corta (nodo i más aguas arriba; j el más aguas abajo de
// los que lo tocan). Devuelve false si no hay ninguna.
bool find_neck(const std::vector<glm::vec2>& axis, const Params& p, std::size_t& out_i,
               std::size_t& out_j) {
    const std::vector<float> s = cumulative_arc(axis);
    const NodeHash hash(axis, p.cutoff_distance_m);
    const float d2 = p.cutoff_distance_m * p.cutoff_distance_m;
    for (std::size_t i = 0; i < axis.size(); ++i) {
        const glm::ivec2 c = hash.cell_of(axis[i]);
        std::size_t best = 0;
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const glm::ivec2 n{c.x + dx, c.y + dz};
                if (n.x < 0 || n.y < 0 || n.x >= hash.nx || n.y >= hash.nz) {
                    continue;
                }
                const std::size_t b = hash.bucket(n);
                for (std::size_t k = hash.start[b]; k < hash.start[b + 1]; ++k) {
                    const std::size_t j = hash.nodes[k];
                    const glm::vec2 d = axis[j] - axis[i];
                    if (j > i && s[j] - s[i] > p.cutoff_min_arc_m && glm::dot(d, d) < d2) {
                        best = std::max(best, j);
                    }
                }
            }
        }
        if (best > 0) {
            out_i = i;
            out_j = best;
            return true;
        }
    }
    return false;
}

} // namespace

std::vector<float> curvature(const std::vector<glm::vec2>& axis) {
    std::vector<float> c(axis.size(), 0.0f);
    for (std::size_t i = 1; i + 1 < axis.size(); ++i) {
        const glm::vec2 a = axis[i] - axis[i - 1];
        const glm::vec2 b = axis[i + 1] - axis[i];
        const float ds = 0.5f * (glm::length(a) + glm::length(b));
        if (ds > 0.0f) {
            c[i] = std::atan2(cross2(a, b), glm::dot(a, b)) / ds;
        }
    }
    return c;
}

std::vector<float> migration_rate(const std::vector<glm::vec2>& axis, const Params& p) {
    // Filtro binomial de la curvatura: la de tres nodos lleva el ruido del
    // remuestreo a la escala del espaciado, que el esquema explícito amplifica
    // en ondulaciones de nodo a nodo.
    const std::vector<float> raw = curvature(axis);
    std::vector<float> c = raw;
    for (std::size_t i = 1; i + 1 < raw.size(); ++i) {
        c[i] = 0.25f * raw[i - 1] + 0.5f * raw[i] + 0.25f * raw[i + 1];
    }
    std::vector<float> rate(axis.size(), 0.0f);
    // Convolución aguas arriba con núcleo exp(−s/L), normalizada: recursiva
    // (filtro IIR), O(n).
    float num = 0.0f;
    float den = 0.0f;
    for (std::size_t i = 0; i < axis.size(); ++i) {
        const float r0 = p.width_m * c[i];
        const float w = i == 0 ? 0.0f
                               : std::exp(-glm::length(axis[i] - axis[i - 1]) / p.decay_length_m);
        num = r0 + w * num;
        den = 1.0f + w * den;
        rate[i] = p.omega * r0 + p.gamma * num / den;
    }
    return rate;
}

void resample(std::vector<glm::vec2>& axis, float spacing_m) {
    if (axis.size() < 2 || spacing_m <= 0.0f) {
        return;
    }
    const std::vector<float> s = cumulative_arc(axis);
    const float total = s.back();
    const int segments = std::max(2, static_cast<int>(std::lround(total / spacing_m)));
    const float h = total / static_cast<float>(segments);
    std::vector<glm::vec2> out;
    out.reserve(static_cast<std::size_t>(segments) + 1);
    const std::size_t last = axis.size() - 1;
    std::size_t j = 0;
    for (int k = 0; k <= segments; ++k) {
        const float target = std::min(static_cast<float>(k) * h, total);
        while (j + 1 < last && s[j + 1] < target) {
            ++j;
        }
        const float seg = s[j + 1] - s[j];
        const float t = seg > 0.0f ? std::clamp((target - s[j]) / seg, 0.0f, 1.0f) : 0.0f;
        const glm::vec2 p0 = axis[j == 0 ? 0 : j - 1];
        const glm::vec2 p3 = axis[std::min(j + 2, last)];
        out.push_back(catmull_rom(p0, axis[j], axis[j + 1], p3, t));
    }
    out.front() = axis.front();
    out.back() = axis.back();
    axis = std::move(out);
}

std::vector<Cutoff> neck_cutoffs(std::vector<glm::vec2>& axis, const Params& p, float time_yr) {
    std::vector<Cutoff> cuts;
    std::size_t i = 0;
    std::size_t j = 0;
    while (axis.size() > 4 && find_neck(axis, p, i, j)) {
        Cutoff cut;
        cut.time_yr = time_yr;
        cut.loop.assign(axis.begin() + static_cast<std::ptrdiff_t>(i),
                        axis.begin() + static_cast<std::ptrdiff_t>(j) + 1);
        axis.erase(axis.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                   axis.begin() + static_cast<std::ptrdiff_t>(j));
        smooth_join(axis, i, std::max(p.fixed_end_nodes, 1));
        cuts.push_back(std::move(cut));
    }
    return cuts;
}

std::vector<Cutoff> step(Channel& channel, const Params& p, const BankErodibility& erodibility,
                         const BankDisturbance& disturbance) {
    std::vector<glm::vec2>& axis = channel.axis;
    if (axis.size() < 3) {
        return {};
    }
    const std::vector<float> rate = migration_rate(axis, p);
    const float max_step = kMaxStepFraction * p.node_spacing_m;
    const std::size_t fixed = static_cast<std::size_t>(std::max(p.fixed_end_nodes, 1));
    std::vector<glm::vec2> moved = axis;
    for (std::size_t i = fixed; i + fixed < axis.size(); ++i) {
        const glm::vec2 t = tangent_at(axis, i);
        const glm::vec2 right{t.y, -t.x};
        const float extra = disturbance ? disturbance(axis[i], channel.time_yr) : 0.0f;
        const float r = p.migration_m_yr * rate[i] + extra;
        const glm::vec2 outward = r >= 0.0f ? right : -right;
        const float e = erodibility ? erodibility(axis[i], outward) : 1.0f;
        const float d = std::clamp(e * r * p.dt_yr, -max_step, max_step);
        moved[i] = axis[i] + right * d;
    }
    axis = std::move(moved);
    resample(axis, p.node_spacing_m);
    channel.time_yr += p.dt_yr;
    return neck_cutoffs(axis, p, channel.time_yr);
}

float arc_length(const std::vector<glm::vec2>& axis) {
    return axis.empty() ? 0.0f : cumulative_arc(axis).back();
}

float sinuosity(const std::vector<glm::vec2>& axis) {
    if (axis.size() < 2) {
        return 1.0f;
    }
    const float chord = glm::length(axis.back() - axis.front());
    return chord > 0.0f ? arc_length(axis) / chord : 1.0f;
}

} // namespace terrain::meander
