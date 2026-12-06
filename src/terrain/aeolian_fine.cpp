// Forma de la arena a resolución fina: borde de cresta reconstruido y
// relajación al ángulo de reposo sobre alturas continuas.

#include "terrain/aeolian.h"
#include "terrain/aeolian_grid.h"

#include <atomic>
#include <execution>
#include <numeric>

namespace terrain::aeolian {

using namespace grid;

namespace {

constexpr float kBrinkLeeTan = 0.36f; // tan 20°

// Exceso sobre el reposo de la celda i hacia su vecina d (0 si no hay
// vecina dentro del grid o no se supera). Bordes cerrados.
float excess_to(const std::vector<float>& h, int res, float limit_ortho, int x, int z, int d) {
    const int nx = x + kDx[d];
    const int nz = z + kDz[d];
    if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
        return 0.0f;
    }
    return std::max(0.0f, h[at(x, z, res)] - h[at(nx, nz, res)] - limit_ortho * kDist[d]);
}

// Estado de la relajación. Solo se evalúan las filas cuyo entorno cambió en
// la iteración anterior: tras la primera pasada completa, la inestabilidad
// queda en franjas estrechas (caras recién retocadas).
struct Relax {
    int res = 0;
    float limit_ortho = 0.0f;
    std::vector<float>& sand;
    const std::vector<float>& bed;
    std::vector<int> rows;
    std::vector<float> h;
    std::vector<float> ratio; // fracción del exceso total que cede la celda
    std::vector<float> delta;
    std::vector<std::uint8_t> check; // filas a evaluar
    std::vector<std::uint8_t> sent;  // filas con celdas que ceden arena
};

bool sent_near(const Relax& r, int z, int reach) {
    for (int k = std::max(0, z - reach); k <= std::min(r.res - 1, z + reach); ++k) {
        if (r.sent[static_cast<std::size_t>(k)]) {
            return true;
        }
    }
    return false;
}

// Cada celda con arena de una fila marcada decide qué fracción de su exceso
// total cede (la mitad del mayor exceso, sin vaciarse).
bool relax_decide(Relax& r) {
    std::atomic<bool> moved{false};
    std::for_each(std::execution::par, r.rows.begin(), r.rows.end(), [&](int z) {
        r.sent[static_cast<std::size_t>(z)] = 0;
        if (!r.check[static_cast<std::size_t>(z)]) {
            return;
        }
        bool row_moved = false;
        for (int x = 0; x < r.res; ++x) {
            const std::size_t i = at(x, z, r.res);
            if (r.sand[i] <= 0.0f) {
                continue;
            }
            float total = 0.0f;
            float worst = 0.0f;
            for (int d = 0; d < kNbr; ++d) {
                const float e = excess_to(r.h, r.res, r.limit_ortho, x, z, d);
                total += e;
                worst = std::max(worst, e);
            }
            if (worst > 1e-3f) {
                r.ratio[i] = std::min(r.sand[i], 0.5f * worst) / total;
                row_moved = true;
            }
        }
        if (row_moved) {
            r.sent[static_cast<std::size_t>(z)] = 1;
            moved.store(true, std::memory_order_relaxed);
        }
    });
    return moved.load();
}

// Cada celda resta lo que cede y recoge lo que le ceden sus vecinas
// (gather), con el mismo exceso que calcularon ellas; luego se confirma.
void relax_apply(Relax& r) {
    const int res = r.res;
    std::for_each(std::execution::par, r.rows.begin(), r.rows.end(), [&](int z) {
        if (!sent_near(r, z, 1)) {
            return;
        }
        for (int x = 0; x < res; ++x) {
            const std::size_t i = at(x, z, res);
            float d_i = 0.0f;
            for (int d = 0; d < kNbr; ++d) {
                if (r.ratio[i] > 0.0f) {
                    d_i -= r.ratio[i] * excess_to(r.h, res, r.limit_ortho, x, z, d);
                }
                const int nx = x + kDx[d];
                const int nz = z + kDz[d];
                if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                    continue;
                }
                const std::size_t j = at(nx, nz, res);
                if (r.ratio[j] > 0.0f) {
                    d_i += r.ratio[j] * excess_to(r.h, res, r.limit_ortho, nx, nz, kOpposite[d]);
                }
            }
            r.delta[i] = d_i;
        }
    });
    std::for_each(std::execution::par, r.rows.begin(), r.rows.end(), [&](int z) {
        if (!sent_near(r, z, 1)) {
            return;
        }
        for (int x = 0; x < res; ++x) {
            const std::size_t i = at(x, z, res);
            r.sand[i] = std::max(0.0f, r.sand[i] + r.delta[i]);
            r.h[i] = r.bed[i] + r.sand[i];
            r.delta[i] = 0.0f;
        }
    });
    std::for_each(std::execution::par, r.rows.begin(), r.rows.end(), [&](int z) {
        if (r.sent[static_cast<std::size_t>(z)]) {
            std::fill_n(r.ratio.begin() + static_cast<std::ptrdiff_t>(at(0, z, res)), res, 0.0f);
        }
    });
    for (int z = 0; z < res; ++z) {
        r.check[static_cast<std::size_t>(z)] = sent_near(r, z, 2) ? 1 : 0;
    }
}

} // namespace

int relax_repose(std::vector<float>& sand_m, const std::vector<float>& bedrock, int res,
                 float cell_m, float repose_tan, int max_iters) {
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    if (res < 3 || sand_m.size() != n || bedrock.size() != n) {
        return 0;
    }
    const auto r_rows = static_cast<std::size_t>(res);
    Relax r{res,
            repose_tan * cell_m,
            sand_m,
            bedrock,
            iota_rows(res),
            std::vector<float>(n),
            std::vector<float>(n, 0.0f),
            std::vector<float>(n, 0.0f),
            std::vector<std::uint8_t>(r_rows, 1),
            std::vector<std::uint8_t>(r_rows, 0)};
    for (std::size_t i = 0; i < n; ++i) {
        r.h[i] = bedrock[i] + sand_m[i];
    }
    int it = 0;
    for (; it < max_iters; ++it) {
        if (!relax_decide(r)) {
            break;
        }
        relax_apply(r);
    }
    return it;
}

double sharpen_brinks(std::vector<float>& sand_m, const std::vector<float>& bedrock, int res,
                      float cell_m, float to_x, float to_z, float reach_m, float max_fill_m) {
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    if (res < 3 || sand_m.size() != n || bedrock.size() != n || reach_m <= 0.0f) {
        return 0.0;
    }
    std::vector<float> h(n);
    for (std::size_t i = 0; i < n; ++i) {
        h[i] = bedrock[i] + sand_m[i];
    }
    // Cota bilineal en coordenadas de celda (recortada al grid).
    const auto sample = [&](float fx, float fz) {
        fx = std::clamp(fx, 0.0f, static_cast<float>(res - 1));
        fz = std::clamp(fz, 0.0f, static_cast<float>(res - 1));
        const int x0 = std::min(static_cast<int>(fx), res - 2);
        const int z0 = std::min(static_cast<int>(fz), res - 2);
        const float tx = fx - static_cast<float>(x0);
        const float tz = fz - static_cast<float>(z0);
        return (h[at(x0, z0, res)] * (1.0f - tx) + h[at(x0 + 1, z0, res)] * tx) * (1.0f - tz)
             + (h[at(x0, z0 + 1, res)] * (1.0f - tx) + h[at(x0 + 1, z0 + 1, res)] * tx) * tz;
    };
    // Caída mínima del flanco de sotavento entre las dos muestras para
    // considerarlo cara de avalancha (pendiente de 20°).
    const float lee_drop = reach_m * kBrinkLeeTan;
    const float rx = to_x * reach_m / cell_m;
    const float rz = to_z * reach_m / cell_m;
    const auto rows = iota_rows(res);
    std::vector<double> row_added(static_cast<std::size_t>(res), 0.0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        double added = 0.0;
        for (int x = 0; x < res; ++x) {
            const std::size_t i = at(x, z, res);
            if (sand_m[i] <= 0.0f) {
                continue;
            }
            const float fx = static_cast<float>(x);
            const float fz = static_cast<float>(z);
            // Prolongación lineal de cada flanco desde dos muestras a
            // barlovento y dos a sotavento: su intersección es el borde.
            // Solo es un borde de cresta si barlovento sube y sotavento cae
            // como una cara de avalancha; en el resto (laderas, rugosidad)
            // no se toca nada.
            const float up1 = sample(fx - rx, fz - rz);
            const float up2 = sample(fx - 2.0f * rx, fz - 2.0f * rz);
            const float down1 = sample(fx + rx, fz + rz);
            const float down2 = sample(fx + 2.0f * rx, fz + 2.0f * rz);
            if (up1 < up2 || down1 - down2 < lee_drop) {
                continue;
            }
            const float fill =
                std::min(std::min(2.0f * up1 - up2, 2.0f * down1 - down2) - h[i], max_fill_m);
            if (fill > 0.0f) {
                sand_m[i] += fill;
                added += static_cast<double>(fill);
            }
        }
        row_added[static_cast<std::size_t>(z)] = added;
    });
    const double total = std::accumulate(row_added.begin(), row_added.end(), 0.0);
    return total * static_cast<double>(cell_m) * static_cast<double>(cell_m);
}

} // namespace terrain::aeolian
