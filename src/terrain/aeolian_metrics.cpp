// Métricas de forma de un campo de dunas: pendientes de la arena (cara de
// avalancha frente a barlovento), altura cresta–interduna y espaciado.

#include "terrain/aeolian.h"

#include <algorithm>
#include <cmath>

namespace terrain::aeolian {

namespace {

constexpr float kRadToDeg = 180.0f / 3.14159265f;
constexpr float kSandMinM = 0.5f;      // espesor desde el que la celda es arena
constexpr float kAspectMinDeg = 3.0f;  // por debajo, la cara no tiene orientación
constexpr float kSlipLoDeg = 30.0f;
constexpr float kSlipHiDeg = 34.0f;
constexpr float kOverReposeDeg = 35.0f;
constexpr float kCrestWindowM = 400.0f; // semiancho de la ventana de interduna
// Relieve mínimo de una cresta para contar como duna: por debajo son
// ondulaciones del manto de arena, no dunas.
constexpr float kMinDuneM = 10.0f;
constexpr int kFrame = 2;

std::size_t at(int x, int z, int res) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
         + static_cast<std::size_t>(x);
}

float percentile(std::vector<float> v, float q) {
    if (v.empty()) {
        return 0.0f;
    }
    const auto k = static_cast<std::size_t>(q * static_cast<float>(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(k), v.end());
    return v[k];
}

// Mínimo móvil separable de semiancho r (celdas), bordes recortados.
std::vector<float> min_filter(const std::vector<float>& f, int res, int r) {
    std::vector<float> tmp(f.size());
    std::vector<float> out(f.size());
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            float m = f[at(x, z, res)];
            for (int k = std::max(0, x - r); k <= std::min(res - 1, x + r); ++k) {
                m = std::min(m, f[at(k, z, res)]);
            }
            tmp[at(x, z, res)] = m;
        }
    }
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            float m = tmp[at(x, z, res)];
            for (int k = std::max(0, z - r); k <= std::min(res - 1, z + r); ++k) {
                m = std::min(m, tmp[at(x, k, res)]);
            }
            out[at(x, z, res)] = m;
        }
    }
    return out;
}

// Espaciado dominante: primer máximo de la autocorrelación del espesor de
// arena a lo largo del viento, tras su primer cruce por cero.
float dominant_wavelength(const std::vector<float>& sand, int res, float cell_m,
                          float to_x, float to_z) {
    double mean = 0.0;
    for (const float s : sand) {
        mean += static_cast<double>(s);
    }
    mean /= static_cast<double>(sand.size());
    const int max_lag = res / 2;
    const int stride = std::max(1, res / 256);
    std::vector<double> corr(static_cast<std::size_t>(max_lag + 1), 0.0);
    for (int lag = 0; lag <= max_lag; ++lag) {
        const int ox = static_cast<int>(std::lround(to_x * static_cast<float>(lag)));
        const int oz = static_cast<int>(std::lround(to_z * static_cast<float>(lag)));
        double acc = 0.0;
        std::size_t count = 0;
        for (int z = 0; z < res; z += stride) {
            const int z2 = z + oz;
            if (z2 < 0 || z2 >= res) {
                continue;
            }
            for (int x = 0; x < res; x += stride) {
                const int x2 = x + ox;
                if (x2 < 0 || x2 >= res) {
                    continue;
                }
                acc += (static_cast<double>(sand[at(x, z, res)]) - mean)
                     * (static_cast<double>(sand[at(x2, z2, res)]) - mean);
                ++count;
            }
        }
        corr[static_cast<std::size_t>(lag)] = count > 0 ? acc / static_cast<double>(count) : 0.0;
    }
    int lag = 1;
    while (lag < max_lag && corr[static_cast<std::size_t>(lag)] > 0.0) {
        ++lag;
    }
    int best = 0;
    double best_c = 0.0;
    for (; lag < max_lag; ++lag) {
        const double c = corr[static_cast<std::size_t>(lag)];
        if (c > best_c && c >= corr[static_cast<std::size_t>(lag - 1)]
            && c >= corr[static_cast<std::size_t>(lag + 1)]) {
            best_c = c;
            best = lag;
        }
    }
    return static_cast<float>(best) * cell_m;
}

} // namespace

ErgMetrics measure_erg(const std::vector<float>& sand_m, const std::vector<float>& bedrock,
                       int res, float cell_m, float to_x, float to_z) {
    ErgMetrics m;
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    if (res < 2 * kFrame + 3 || sand_m.size() != n || bedrock.size() != n) {
        return m;
    }
    std::vector<float> h(n);
    double sand_sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        h[i] = bedrock[i] + sand_m[i];
        sand_sum += static_cast<double>(sand_m[i]);
    }
    m.mean_sand_m = static_cast<float>(sand_sum / static_cast<double>(n));

    std::size_t cells = 0, sand_cells = 0, slip = 0, over = 0, lee_n = 0, stoss_n = 0;
    double lee_sum = 0.0, stoss_sum = 0.0;
    for (int z = kFrame; z < res - kFrame; ++z) {
        for (int x = kFrame; x < res - kFrame; ++x) {
            ++cells;
            const std::size_t i = at(x, z, res);
            if (sand_m[i] < kSandMinM) {
                continue;
            }
            ++sand_cells;
            const float gx = (h[at(x + 1, z, res)] - h[at(x - 1, z, res)]) / (2.0f * cell_m);
            const float gz = (h[at(x, z + 1, res)] - h[at(x, z - 1, res)]) / (2.0f * cell_m);
            const float g = std::sqrt(gx * gx + gz * gz);
            const float deg = std::atan(g) * kRadToDeg;
            m.max_sand_slope_deg = std::max(m.max_sand_slope_deg, deg);
            slip += (deg >= kSlipLoDeg && deg <= kSlipHiDeg) ? 1 : 0;
            over += deg > kOverReposeDeg ? 1 : 0;
            if (deg < kAspectMinDeg) {
                continue;
            }
            // Cuesta abajo = −gradiente; a sotavento si apunta con el viento.
            if (-(gx * to_x + gz * to_z) > 0.0f) {
                lee_sum += static_cast<double>(deg);
                ++lee_n;
            } else {
                stoss_sum += static_cast<double>(deg);
                ++stoss_n;
            }
        }
    }
    const auto frac = [](std::size_t a, std::size_t b) {
        return b > 0 ? static_cast<float>(a) / static_cast<float>(b) : 0.0f;
    };
    m.sand_area_frac = frac(sand_cells, cells);
    m.slip_face_frac = frac(slip, sand_cells);
    m.over_repose_frac = frac(over, sand_cells);
    m.lee_mean_slope_deg = lee_n > 0 ? static_cast<float>(lee_sum / static_cast<double>(lee_n)) : 0.0f;
    m.stoss_mean_slope_deg =
        stoss_n > 0 ? static_cast<float>(stoss_sum / static_cast<double>(stoss_n)) : 0.0f;

    // Altura de duna: en cada cresta (máximo local 3×3 sobre arena), cota
    // sobre la interduna más baja a menos de kCrestWindowM.
    const int r = std::max(1, static_cast<int>(kCrestWindowM / cell_m));
    const std::vector<float> floor_h = min_filter(h, res, r);
    std::vector<float> heights;
    for (int z = kFrame; z < res - kFrame; ++z) {
        for (int x = kFrame; x < res - kFrame; ++x) {
            const std::size_t i = at(x, z, res);
            if (sand_m[i] < kSandMinM) {
                continue;
            }
            bool peak = true;
            for (int dz = -1; dz <= 1 && peak; ++dz) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if ((dx != 0 || dz != 0) && h[at(x + dx, z + dz, res)] > h[i]) {
                        peak = false;
                        break;
                    }
                }
            }
            if (peak && h[i] - floor_h[i] > kMinDuneM) {
                heights.push_back(h[i] - floor_h[i]);
            }
        }
    }
    m.dune_height_p50_m = percentile(heights, 0.50f);
    m.dune_height_p95_m = percentile(heights, 0.95f);
    m.wavelength_m = dominant_wavelength(sand_m, res, cell_m, to_x, to_z);
    return m;
}

} // namespace terrain::aeolian
