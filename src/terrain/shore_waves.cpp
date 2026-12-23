#include "terrain/shore_waves.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <vector>

namespace terrain {

namespace {

constexpr float kTwoPi = 6.28318531f;
// Calado mínimo de la celeridad: en la película de orilla la ola ya es
// lavado (swash), no una onda que se propague por √(g·h).
constexpr float kMinDepthM = 0.05f;
// Suavizado final de τ (cajas 3×3): la eikonal discreta deja quiebros de
// métrica a lo largo de las aristas de la rejilla que se verían en las crestas.
constexpr int kBlurPasses = 2;

struct Step {
    int dx;
    int dz;
};
// Vecindad de 16: ortogonales, diagonales y pasos de caballo.
constexpr Step kSteps[16] = {{1, 0},  {-1, 0}, {0, 1},  {0, -1}, {1, 1},  {1, -1},
                             {-1, 1}, {-1, -1}, {1, 2},  {2, 1},  {-1, 2}, {-2, 1},
                             {1, -2}, {2, -1}, {-1, -2}, {-2, -1}};

struct Node {
    float t;
    std::size_t i;
};
struct Later {
    bool operator()(const Node& a, const Node& b) const { return a.t > b.t; }
};

// Instante de llegada a la orilla de una muestra de mar en contacto con
// tierra: distancia al cruce por cero del calado (interpolado a lo largo de
// cada eje con tierra) recorrida a la celeridad del medio calado.
float seed_time(const std::vector<float>& depth, int res, float cell_m, float period_s,
                int x, int z) {
    const float h = depth[static_cast<std::size_t>(z) * res + x];
    float best = -1.0f;
    constexpr Step kAxial[4] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (const Step s : kAxial) {
        const int nx = x + s.dx;
        const int nz = z + s.dz;
        if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
            continue;
        }
        const float hn = depth[static_cast<std::size_t>(nz) * res + nx];
        if (hn > 0.0f) {
            continue;
        }
        const float frac = h / (h - hn); // 0 en la muestra, 1 en la vecina seca
        const float t = frac * cell_m / wave_celerity(0.5f * h, period_s);
        best = best < 0.0f ? t : std::min(best, t);
    }
    return best;
}

void blur_travel(std::vector<float>& tau, const std::vector<float>& depth, int res) {
    std::vector<float> next = tau;
    for (int pass = 0; pass < kBlurPasses; ++pass) {
        for (int z = 1; z < res - 1; ++z) {
            for (int x = 1; x < res - 1; ++x) {
                const std::size_t i = static_cast<std::size_t>(z) * res + x;
                if (depth[i] <= 0.0f || tau[i] >= kShoreTravelCapS) {
                    continue;
                }
                float sum = 0.0f;
                float weight = 0.0f;
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const std::size_t j = static_cast<std::size_t>(z + dz) * res + (x + dx);
                        if (depth[j] <= 0.0f) {
                            continue;
                        }
                        const float w = (dx == 0 ? 2.0f : 1.0f) * (dz == 0 ? 2.0f : 1.0f);
                        sum += w * tau[j];
                        weight += w;
                    }
                }
                next[i] = sum / weight;
            }
        }
        tau = next;
    }
}

// Rejilla res² interpolada en coordenadas de celda (x, z) dentro de ella.
float bilinear(const std::vector<float>& grid, int res, float x, float z) {
    const int x0 = std::clamp(static_cast<int>(x), 0, res - 2);
    const int z0 = std::clamp(static_cast<int>(z), 0, res - 2);
    const float tx = x - static_cast<float>(x0);
    const float tz = z - static_cast<float>(z0);
    const std::size_t i = static_cast<std::size_t>(z0) * res + x0;
    const float near_z = grid[i] + (grid[i + 1] - grid[i]) * tx;
    const float far_z = grid[i + res] + (grid[i + res + 1] - grid[i + res]) * tx;
    return near_z + (far_z - near_z) * tz;
}

} // namespace

float wave_celerity(float depth_m, float period_s) {
    const float l0 = kGravityMs2 * period_s * period_s / kTwoPi;
    const float h = std::max(depth_m, kMinDepthM);
    // Fenton y McKee (1990): L = L0·tanh((2πh/L0)^¾)^⅔, error < 1.7 %.
    const float l = l0 * std::pow(std::tanh(std::pow(kTwoPi * h / l0, 0.75f)), 2.0f / 3.0f);
    return l / period_s;
}

std::vector<float> wave_travel_time(const std::vector<float>& depth_m, int res, float cell_m,
                                    float period_s) {
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    std::vector<float> tau(n, kShoreTravelCapS);
    if (depth_m.size() != n || res < 3) {
        return tau;
    }
    std::vector<float> slowness(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        if (depth_m[i] <= 0.0f) {
            tau[i] = 0.0f;
        } else {
            slowness[i] = 1.0f / wave_celerity(depth_m[i], period_s);
        }
    }
    std::priority_queue<Node, std::vector<Node>, Later> open;
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t i = static_cast<std::size_t>(z) * res + x;
            if (depth_m[i] <= 0.0f) {
                continue;
            }
            const float t0 = seed_time(depth_m, res, cell_m, period_s, x, z);
            if (t0 >= 0.0f && t0 < tau[i]) {
                tau[i] = t0;
                open.push({t0, i});
            }
        }
    }
    std::vector<std::uint8_t> done(n, 0);
    while (!open.empty()) {
        const Node node = open.top();
        open.pop();
        if (done[node.i] || node.t > tau[node.i]) {
            continue;
        }
        done[node.i] = 1;
        const int x = static_cast<int>(node.i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(node.i / static_cast<std::size_t>(res));
        for (const Step s : kSteps) {
            const int nx = x + s.dx;
            const int nz = z + s.dz;
            if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                continue;
            }
            const std::size_t j = static_cast<std::size_t>(nz) * res + nx;
            if (done[j] || depth_m[j] <= 0.0f) {
                continue;
            }
            const float len = cell_m * std::sqrt(static_cast<float>(s.dx * s.dx + s.dz * s.dz));
            const float t = node.t + len * 0.5f * (slowness[node.i] + slowness[j]);
            if (t < tau[j] && t < kShoreTravelCapS) {
                tau[j] = t;
                open.push({t, j});
            }
        }
    }
    blur_travel(tau, depth_m, res);
    return tau;
}

SeabedField compute_seabed_field(const TerrainData& data, int res) {
    SeabedField f;
    f.res = res;
    const auto& hf = data.height;
    const int src_res = hf.resolution();
    const float sea = data.config.sea_level;
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    f.depth_m.resize(n);
    f.energy.resize(n);
    // Centro del texel i en celdas del heightfield: (i + ½)/res del lado.
    const float step = static_cast<float>(src_res - 1) / static_cast<float>(res);
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const float fx = (static_cast<float>(x) + 0.5f) * step;
            const float fz = (static_cast<float>(z) + 0.5f) * step;
            const std::size_t ti = static_cast<std::size_t>(z) * res + x;
            f.depth_m[ti] = sea - bilinear(hf.data(), src_res, fx, fz);
            f.energy[ti] = data.wave_energy.empty()
                ? 0.0f : bilinear(data.wave_energy, src_res, fx, fz);
        }
    }
    const float cell_m = hf.size() / static_cast<float>(res);
    f.travel_s = wave_travel_time(f.depth_m, res, cell_m, kShoreWavePeriodS);
    return f;
}

} // namespace terrain
