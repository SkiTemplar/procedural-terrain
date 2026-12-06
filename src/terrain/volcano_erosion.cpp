// Erosión de un edificio volcánico entre erupciones: stream power implícito
// con deposición y difusión de ladera, con la erodibilidad que dicta la edad
// de cada superficie (volcanism.h).

#include "terrain/volcanism.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <execution>
#include <numeric>

namespace terrain::volcanic {

namespace {

constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
// Barridos de Gauss-Seidel del término de sedimento (Yuan et al. 2019: 2-4).
constexpr int kSedimentSweeps = 3;
// Estabilidad de la difusión explícita: D·dt/Δx² por subpaso.
constexpr float kDiffusionCfl = 0.2f;
// Espesor de suelto a partir del cual la celda erosiona como piroclasto.
constexpr float kLooseFullM = 2.0f;
constexpr float kLooseReposeTan = 0.65f;  // ~33°: escoria y ceniza sueltas

// Hash entero → [0, 1): azar determinista por celda y paso, sin RNG de la STL.
float cell_hash01(std::uint32_t i) noexcept {
    std::uint32_t h = i * 0x9E3779B1u;
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return static_cast<float>(h >> 8) * (1.0f / 16777216.0f);
}

float smooth01(float e0, float e1, float x) noexcept {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Red de drenaje D8 de un paso: receptor, distancia, orden topológico (los
// receptores antes que sus donantes) y área drenada.
struct Drainage {
    std::vector<std::uint32_t> receiver;
    std::vector<float> dist;
    std::vector<std::uint32_t> stack;
    std::vector<float> area;
    std::vector<std::uint32_t> ndon;
    std::vector<std::uint32_t> offset;
    std::vector<std::uint32_t> donors;
};

// Receptor estocástico (Fairfield y Leymarie 1991): entre las vecinas más
// bajas, una al azar con probabilidad ∝ pendiente, distinta en cada paso.
// Promediada en el tiempo, la incisión sigue la orientación real de la
// ladera; con el D8 puro, en un cono cada sector de 45° se tallaba en
// cauces rectos y paralelos a la rejilla.
void route(const Edifice& ed, std::uint32_t step_salt, Drainage& d) {
    const int res = ed.res;
    const std::size_t n = ed.ground.size();
    std::vector<int> rows(static_cast<std::size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t i = ed.idx(x, z);
            d.receiver[i] = static_cast<std::uint32_t>(i);
            d.dist[i] = ed.cell_m;
            // El borde del dominio simulado es nivel de base fijo.
            if (x == 0 || z == 0 || x == res - 1 || z == res - 1) {
                continue;
            }
            float slope[8] = {};
            float total = 0.0f;
            for (int k = 0; k < 8; ++k) {
                const std::size_t j = ed.idx(x + kDx[k], z + kDz[k]);
                const float len = k < 4 ? ed.cell_m : ed.cell_m * 1.41421356f;
                slope[k] = std::max((ed.ground[i] - ed.ground[j]) / len, 0.0f);
                total += slope[k];
            }
            if (total <= 0.0f) {
                continue;  // cubeta cerrada: retiene lo que le llega
            }
            float pick = total * cell_hash01(static_cast<std::uint32_t>(i) * 0x27D4EB2Du ^ step_salt);
            int chosen = 7;
            for (int k = 0; k < 8; ++k) {
                pick -= slope[k];
                if (pick < 0.0f && slope[k] > 0.0f) {
                    chosen = k;
                    break;
                }
            }
            while (slope[chosen] <= 0.0f) {
                --chosen;
            }
            d.receiver[i] = static_cast<std::uint32_t>(ed.idx(x + kDx[chosen], z + kDz[chosen]));
            d.dist[i] = chosen < 4 ? ed.cell_m : ed.cell_m * 1.41421356f;
        }
    });
    std::fill(d.ndon.begin(), d.ndon.end(), 0u);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(n); ++i) {
        if (d.receiver[i] != i) {
            ++d.ndon[d.receiver[i]];
        }
    }
    d.offset[0] = 0;
    for (std::size_t i = 0; i < n; ++i) {
        d.offset[i + 1] = d.offset[i] + d.ndon[i];
    }
    std::fill(d.ndon.begin(), d.ndon.end(), 0u);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(n); ++i) {
        const std::uint32_t r = d.receiver[i];
        if (r != i) {
            d.donors[d.offset[r] + d.ndon[r]++] = i;
        }
    }
    std::size_t top = 0;
    for (std::uint32_t b = 0; b < static_cast<std::uint32_t>(n); ++b) {
        if (d.receiver[b] == b) {
            d.stack[top++] = b;
        }
    }
    for (std::size_t s = 0; s < top; ++s) {
        const std::uint32_t c = d.stack[s];
        for (std::uint32_t k = d.offset[c]; k < d.offset[c] + d.ndon[c]; ++k) {
            d.stack[top++] = d.donors[k];
        }
    }
    const float cell_area = ed.cell_m * ed.cell_m;
    std::fill(d.area.begin(), d.area.end(), cell_area);
    for (std::size_t s = n; s-- > 0;) {
        const std::uint32_t i = d.stack[s];
        if (d.receiver[i] != i) {
            d.area[d.receiver[i]] += d.area[i];
        }
    }
}

// Erodibilidad de cada celda por su superficie: la lava fresca no tiene
// escorrentía (infiltra) y gana K al meteorizarse; el suelto erosiona ya.
std::vector<float> erodibility(const Edifice& ed, float now_yr, const ErosionParams& p) {
    std::vector<float> k(ed.ground.size());
    for (std::size_t i = 0; i < k.size(); ++i) {
        const float age = std::max(now_yr - ed.born_yr[i], 0.0f);
        const float weathered = 1.0f - std::exp(-age / p.weathering_yr);
        const float loose = smooth01(0.0f, kLooseFullM, ed.loose_m[i]);
        k[i] = p.k_weathered * weathered + (p.k_loose - p.k_weathered * weathered) * loose;
    }
    return k;
}

// Un paso implícito de incisión con sedimento (h' = (h + F·h_r' + G·Qs/A) /
// (1 + F), Yuan et al. 2019, sin uplift); el sedimento que llega a una
// cubeta cerrada se queda en ella.
void incise_step(Edifice& ed, const Drainage& d, const std::vector<float>& k, float dt,
                 const ErosionParams& p, std::vector<float>& h0, std::vector<float>& fcoef,
                 std::vector<double>& qs) {
    const std::size_t n = ed.ground.size();
    const float cell_area = ed.cell_m * ed.cell_m;
    h0 = ed.ground;
    for (std::size_t i = 0; i < n; ++i) {
        fcoef[i] = d.receiver[i] == i
                       ? -1.0f
                       : k[i] * dt * std::pow(d.area[i], p.area_exponent) / d.dist[i];
    }
    for (int sweep = 0; sweep < kSedimentSweeps; ++sweep) {
        // Volumen erosionado (con signo) acumulado aguas abajo: lo que llega
        // a cada celda desde sus donantes.
        for (std::size_t i = 0; i < n; ++i) {
            qs[i] = 0.0;
        }
        for (std::size_t s = n; s-- > 0;) {
            const std::uint32_t i = d.stack[s];
            const std::uint32_t r = d.receiver[i];
            if (r == i) {
                continue;
            }
            const double own = static_cast<double>(h0[i] - ed.ground[i]) * cell_area;
            qs[r] += std::max(qs[i] + own, 0.0);
        }
        for (std::size_t s = 0; s < n; ++s) {
            const std::uint32_t i = d.stack[s];
            if (fcoef[i] < 0.0f) {
                continue;
            }
            const float hr = ed.ground[d.receiver[i]];
            const float dep = p.deposition_g * static_cast<float>(qs[i]) / d.area[i];
            float target = (h0[i] + fcoef[i] * hr + dep) / (1.0f + fcoef[i]);
            // Sin incisión por debajo del receptor: el implícito ya lo
            // garantiza salvo con deposición, que solo puede rellenar.
            target = std::max(target, std::min(hr, h0[i]));
            ed.ground[i] = sweep == 0
                               ? target
                               : ed.ground[i] + (target - ed.ground[i]) / (1.0f + p.deposition_g);
        }
    }
    // El sedimento que llega a una cubeta cerrada (cráter, hoya tras una
    // colada) la rellena desde el fondo hasta su vecina más baja.
    for (std::size_t i = 0; i < n; ++i) {
        const int x = static_cast<int>(i % static_cast<std::size_t>(ed.res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(ed.res));
        if (d.receiver[i] != i || qs[i] <= 0.0 || x == 0 || z == 0 || x == ed.res - 1
            || z == ed.res - 1) {
            continue;
        }
        float lowest = ed.ground[i] + 1e6f;
        for (int nb = 0; nb < 8; ++nb) {
            lowest = std::min(lowest, ed.ground[ed.idx(x + kDx[nb], z + kDz[nb])]);
        }
        const float fill = std::min(static_cast<float>(qs[i]) / cell_area,
                                    std::max(lowest - ed.ground[i], 0.0f));
        ed.ground[i] += fill;
    }
}

void diffuse(Edifice& ed, float dt, float diffusivity, std::vector<float>& lap) {
    const int res = ed.res;
    const float c = diffusivity * dt / (ed.cell_m * ed.cell_m);
    std::vector<int> rows(static_cast<std::size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t i = ed.idx(x, z);
            if (x == 0 || z == 0 || x == res - 1 || z == res - 1) {
                lap[i] = 0.0f;
                continue;
            }
            lap[i] = ed.ground[i - 1] + ed.ground[i + 1]
                   + ed.ground[i - static_cast<std::size_t>(res)]
                   + ed.ground[i + static_cast<std::size_t>(res)] - 4.0f * ed.ground[i];
        }
    });
    for (std::size_t i = 0; i < lap.size(); ++i) {
        ed.ground[i] += c * lap[i];
    }
}

} // namespace

void erode_edifice(Edifice& ed, float years, float now_yr, const ErosionParams& p,
                   ErosionFields& fields) {
    const std::size_t n = ed.ground.size();
    if (years <= 0.0f || n == 0) {
        return;
    }
    if (fields.alluvium_m.size() != n) {
        fields.alluvium_m.assign(n, 0.0f);
    }
    const std::vector<float> start = ed.ground;
    const int steps = std::max(1, static_cast<int>(std::ceil(years / p.max_step_yr)));
    const float dt = years / static_cast<float>(steps);
    const int diff_steps = std::max(
        1, static_cast<int>(std::ceil(p.diffusion_m2_yr * dt
                                      / (kDiffusionCfl * ed.cell_m * ed.cell_m))));

    Drainage d{std::vector<std::uint32_t>(n), std::vector<float>(n),
               std::vector<std::uint32_t>(n), std::vector<float>(n),
               std::vector<std::uint32_t>(n), std::vector<std::uint32_t>(n + 1),
               std::vector<std::uint32_t>(n)};
    std::vector<float> h0(n);
    std::vector<float> fcoef(n);
    std::vector<double> qs(n);
    std::vector<float> lap(n);
    for (int s = 0; s < steps; ++s) {
        const float t = now_yr - years + dt * static_cast<float>(s + 1);
        const std::vector<float> k = erodibility(ed, t, p);
        const std::vector<float> before = ed.ground;
        const auto salt = static_cast<std::uint32_t>(std::lround(t)) * 0x9E3779B1u
                        + static_cast<std::uint32_t>(s) * 0x85EBCA6Bu;
        route(ed, salt, d);
        incise_step(ed, d, k, dt, p, h0, fcoef, qs);
        for (int ds = 0; ds < diff_steps; ++ds) {
            diffuse(ed, dt / static_cast<float>(diff_steps), p.diffusion_m2_yr, lap);
        }
        // La erosión se come primero el suelto; el depósito es suelto nuevo
        // (abanicos, lahares) y engrosa el aluvión.
        for (std::size_t i = 0; i < n; ++i) {
            const float change = ed.ground[i] - before[i];
            if (change < 0.0f) {
                ed.loose_m[i] = std::max(ed.loose_m[i] + change, 0.0f);
                fields.alluvium_m[i] = std::max(fields.alluvium_m[i] + change, 0.0f);
            } else {
                ed.loose_m[i] += change;
                fields.alluvium_m[i] += change;
            }
        }
    }
    // Transporte no lineal de ladera (Roering et al. 1999) en su límite: por
    // encima de la pendiente crítica el talud falla y su derrubio rueda hasta
    // el reposo. Sin esto, la incisión dejaba aletas de cuchilla entre los
    // barrancos de las paredes del cráter.
    volcanic::relax_slopes(ed, {0, 0, ed.res - 1, ed.res - 1}, now_yr, kLooseReposeTan,
                           p.critical_tan, /*every_wall=*/true);
    fields.rate_m_yr.assign(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        fields.rate_m_yr[i] = (start[i] - ed.ground[i]) / years;
    }
}

} // namespace terrain::volcanic
