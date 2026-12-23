#include "terrain/crop_window.h"

#include "terrain/heightfield.h"

#include <algorithm>
#include <cmath>

namespace terrain {

namespace {

// Celdas macro hacia dentro del borde a las que entra el aporte exterior.
constexpr int kInflowInsetCells = 2;
// Un camino de drenaje que sale del recorte y vuelve a entrar a menos de
// estas celdas de donde salió no es una salida: es la orilla de un cauce que
// entra por el borde (sus celdas drenan al eje por fuera y el eje las devuelve
// dentro). Abrirlas dejaría escapar por ellas el caudal que acaba de entrar.
// Un cauce que sale y vuelve tras un meandro exterior reentra más lejos (dos
// tramos no se acercan a menos de una corta de cuello) y su salida sí lo es.
constexpr int kLeakReentryCells = 24;

// Un tramo de borde inundado es un lago si en algún punto alcanza este fondo
// (m). Por debajo son pozas de un cauce o películas del relleno macro en los
// llanos: retenerlas cegaría la salida de los arroyos.
constexpr float kMinPoolDepthM = 0.8f;

std::size_t grid_index(int x, int z, int res) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
         + static_cast<std::size_t>(x);
}

// Aporte macro (m²) en celdas finas, por la celda fina más baja de su celda
// macro.
std::vector<float> inflow_cells_fine(const std::vector<float>& macro_inflow_m2, int macro_res,
                                     const Heightfield& hf) {
    const int res = hf.resolution();
    const float scale = static_cast<float>(res - 1) / static_cast<float>(macro_res - 1);
    const int radius = static_cast<int>(std::ceil(scale));
    const float inv_cell_area = 1.0f / (hf.cell_size() * hf.cell_size());
    std::vector<float> out(hf.data().size(), 0.0f);
    for (int mz = 0; mz < macro_res; ++mz) {
        for (int mx = 0; mx < macro_res; ++mx) {
            const float a = macro_inflow_m2[grid_index(mx, mz, macro_res)];
            if (a <= 0.0f) {
                continue;
            }
            const int fx = static_cast<int>(std::lround(static_cast<float>(mx) * scale));
            const int fz = static_cast<int>(std::lround(static_cast<float>(mz) * scale));
            int best_x = std::clamp(fx, 1, res - 2);
            int best_z = std::clamp(fz, 1, res - 2);
            for (int dz = -radius; dz <= radius; ++dz) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    const int x = std::clamp(fx + dx, 1, res - 2);
                    const int z = std::clamp(fz + dz, 1, res - 2);
                    if (hf.at(x, z) < hf.at(best_x, best_z)) {
                        best_x = x;
                        best_z = z;
                    }
                }
            }
            out[grid_index(best_x, best_z, res)] += a * inv_cell_area;
        }
    }
    return out;
}

// Sellado del borde fino: cada muestra del borde toma el de la celda macro
// del borde más cercana.
std::vector<std::uint8_t> sealed_fine(const std::vector<std::uint8_t>& macro_sealed,
                                      int macro_res, int res) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(res) * static_cast<std::size_t>(res), 0);
    const float to_macro = static_cast<float>(macro_res - 1) / static_cast<float>(res - 1);
    const auto macro_of = [&](int f) {
        return std::clamp(static_cast<int>(std::lround(static_cast<float>(f) * to_macro)), 0,
                          macro_res - 1);
    };
    for (int k = 0; k < res; ++k) {
        const int m = macro_of(k);
        out[grid_index(k, 0, res)] = macro_sealed[grid_index(m, 0, macro_res)];
        out[grid_index(k, res - 1, res)] = macro_sealed[grid_index(m, macro_res - 1, macro_res)];
        out[grid_index(0, k, res)] = macro_sealed[grid_index(0, m, macro_res)];
        out[grid_index(res - 1, k, res)] = macro_sealed[grid_index(macro_res - 1, m, macro_res)];
    }
    return out;
}

// Lámina del borde fino: la más alta de la celda macro más cercana y sus dos
// contiguas a lo largo del borde. El lago fino llega hasta la orilla, que cae
// en una celda macro ya sin agua: sin ellas se vaciaría por esa franja.
std::vector<float> pool_fine(const std::vector<float>& macro_pool, int macro_res, int res) {
    std::vector<float> out(static_cast<std::size_t>(res) * static_cast<std::size_t>(res),
                           CropBoundary::kNoPool);
    const float to_macro = static_cast<float>(macro_res - 1) / static_cast<float>(res - 1);
    for (int k = 0; k < res; ++k) {
        const int m = static_cast<int>(std::lround(static_cast<float>(k) * to_macro));
        for (int j = std::max(m - 1, 0); j <= std::min(m + 1, macro_res - 1); ++j) {
            const auto raise = [&](int x, int z, int mx, int mz) {
                float& level = out[grid_index(x, z, res)];
                level = std::max(level, macro_pool[grid_index(mx, mz, macro_res)]);
            };
            raise(k, 0, j, 0);
            raise(k, res - 1, j, macro_res - 1);
            raise(0, k, 0, j);
            raise(res - 1, k, macro_res - 1, j);
        }
    }
    return out;
}

} // namespace

std::vector<float> window_inflow_m2(const std::vector<float>& drainage_m2,
                                    const std::vector<std::uint32_t>& receiver, int sres,
                                    int margin, int res) {
    const std::size_t n = static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres);
    if (drainage_m2.size() != n || receiver.size() != n || margin <= 0) {
        return {};
    }
    const auto inset = [&](std::uint32_t c, int band) {
        const int x = static_cast<int>(c % static_cast<std::uint32_t>(sres)) - margin;
        const int z = static_cast<int>(c / static_cast<std::uint32_t>(sres)) - margin;
        return x >= band && z >= band && x < res - band && z < res - band;
    };
    std::vector<float> out(static_cast<std::size_t>(res) * static_cast<std::size_t>(res), 0.0f);
    for (std::uint32_t j = 0; j < static_cast<std::uint32_t>(n); ++j) {
        std::uint32_t c = receiver[j];
        if (c == j || inset(j, 0) || !inset(c, 0)) {
            continue;
        }
        // El aporte entra en la hidrología fina unas celdas dentro, aguas
        // abajo del cruce: en la celda misma del borde el lecho fino puede
        // quedar a la cota de sus vecinas de borde. Si el camino vuelve a
        // salir, el aporte se cuenta donde vuelva a entrar.
        while (!inset(c, kInflowInsetCells) && inset(c, 0) && receiver[c] != c) {
            c = receiver[c];
        }
        if (!inset(c, 0)) {
            continue;
        }
        const int x = static_cast<int>(c % static_cast<std::uint32_t>(sres)) - margin;
        const int z = static_cast<int>(c / static_cast<std::uint32_t>(sres)) - margin;
        out[grid_index(x, z, res)] += drainage_m2[j];
    }
    return out;
}

std::vector<std::uint8_t> window_sealed_border(const std::vector<std::uint32_t>& receiver,
                                               int sres, int margin, int res) {
    const std::size_t n = static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres);
    if (receiver.size() != n || margin <= 0) {
        return {};
    }
    std::vector<std::uint8_t> out(static_cast<std::size_t>(res) * static_cast<std::size_t>(res), 0);
    const auto seal = [&](int x, int z) {
        const std::uint32_t r = receiver[grid_index(x + margin, z + margin, sres)];
        const int rx = static_cast<int>(r % static_cast<std::uint32_t>(sres)) - margin;
        const int rz = static_cast<int>(r / static_cast<std::uint32_t>(sres)) - margin;
        const auto outside = [&](std::uint32_t c) {
            const int cx = static_cast<int>(c % static_cast<std::uint32_t>(sres)) - margin;
            const int cz = static_cast<int>(c / static_cast<std::uint32_t>(sres)) - margin;
            return cx < 0 || cz < 0 || cx >= res || cz >= res;
        };
        bool leaves = rx < 0 || rz < 0 || rx >= res || rz >= res;
        std::uint32_t c = r;
        for (int k = 0; leaves && k < 4 * sres && receiver[c] != c; ++k) {
            c = receiver[c];
            if (outside(c)) {
                continue;
            }
            const int cx = static_cast<int>(c % static_cast<std::uint32_t>(sres)) - margin;
            const int cz = static_cast<int>(c / static_cast<std::uint32_t>(sres)) - margin;
            leaves = std::max(std::abs(cx - x), std::abs(cz - z)) > kLeakReentryCells;
            break;
        }
        out[grid_index(x, z, res)] = leaves ? 0 : 1;
    };
    for (int k = 0; k < res; ++k) {
        seal(k, 0);
        seal(k, res - 1);
        seal(0, k);
        seal(res - 1, k);
    }
    return out;
}

std::vector<float> window_border_pool(const std::vector<float>& filled_m,
                                      const std::vector<float>& relief_m, float datum, int sres,
                                      int margin, int res) {
    const std::size_t n = static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres);
    if (filled_m.size() != n || relief_m.size() != n || margin <= 0) {
        return {};
    }
    std::vector<float> out(static_cast<std::size_t>(res) * static_cast<std::size_t>(res),
                           CropBoundary::kNoPool);
    // Recorre un lado (celda = inicio + k·paso) por tramos inundados seguidos.
    const auto mark_side = [&](int x0, int z0, int dx, int dz) {
        const auto simulated = [&](int k) {
            return grid_index(x0 + k * dx + margin, z0 + k * dz + margin, sres);
        };
        const auto depth = [&](int k) { return filled_m[simulated(k)] - relief_m[simulated(k)]; };
        for (int k = 0; k < res; ++k) {
            const int first = k;
            float deepest = 0.0f;
            for (; k < res && depth(k) > 0.0f; ++k) {
                deepest = std::max(deepest, depth(k));
            }
            if (deepest < kMinPoolDepthM) {
                continue;
            }
            for (int j = first; j < k; ++j) {
                out[grid_index(x0 + j * dx, z0 + j * dz, res)] = datum + filled_m[simulated(j)];
            }
        }
    };
    mark_side(0, 0, 1, 0);
    mark_side(0, res - 1, 1, 0);
    mark_side(0, 0, 0, 1);
    mark_side(res - 1, 0, 0, 1);
    return out;
}

CropBoundary crop_boundary_fine(const std::vector<float>& macro_inflow_m2,
                                const std::vector<std::uint8_t>& macro_sealed,
                                const std::vector<float>& macro_pool, int macro_res,
                                const Heightfield& hf) {
    CropBoundary boundary;
    const std::size_t macro_n =
        static_cast<std::size_t>(macro_res) * static_cast<std::size_t>(macro_res);
    if (macro_res < 2) {
        return boundary;
    }
    if (macro_inflow_m2.size() == macro_n) {
        boundary.inflow_cells = inflow_cells_fine(macro_inflow_m2, macro_res, hf);
    }
    if (macro_sealed.size() == macro_n) {
        boundary.sealed = sealed_fine(macro_sealed, macro_res, hf.resolution());
    }
    if (macro_pool.size() == macro_n) {
        boundary.pool_level = pool_fine(macro_pool, macro_res, hf.resolution());
    }
    return boundary;
}

void keep_trunk_clear(Heightfield& hf, const std::vector<float>& before,
                      const std::vector<float>& macro_drainage_m2,
                      const std::vector<float>& macro_inflow_m2, int macro_res, float bank_m) {
    const std::size_t macro_n =
        static_cast<std::size_t>(macro_res) * static_cast<std::size_t>(macro_res);
    if (macro_res < 2 || before.size() != hf.data().size()
        || macro_drainage_m2.size() != macro_n || macro_inflow_m2.size() != macro_n) {
        return;
    }
    const float trunk_m2 =
        0.5f * *std::max_element(macro_inflow_m2.begin(), macro_inflow_m2.end());
    if (trunk_m2 <= 0.0f) {
        return;
    }
    const int res = hf.resolution();
    const float scale = static_cast<float>(res - 1) / static_cast<float>(macro_res - 1);
    const int reach = static_cast<int>(std::ceil(0.5f * scale + bank_m / hf.cell_size()));
    for (int mz = 0; mz < macro_res; ++mz) {
        for (int mx = 0; mx < macro_res; ++mx) {
            if (macro_drainage_m2[grid_index(mx, mz, macro_res)] < trunk_m2) {
                continue;
            }
            const int fx = static_cast<int>(std::lround(static_cast<float>(mx) * scale));
            const int fz = static_cast<int>(std::lround(static_cast<float>(mz) * scale));
            for (int z = std::max(fz - reach, 0); z <= std::min(fz + reach, res - 1); ++z) {
                for (int x = std::max(fx - reach, 0); x <= std::min(fx + reach, res - 1); ++x) {
                    const std::size_t i = grid_index(x, z, res);
                    hf.data()[i] = std::min(hf.data()[i], before[i]);
                }
            }
        }
    }
}

Stratigraphy strata_to_world(const Stratigraphy& lem_strata, const std::vector<float>& uplift,
                             float uplift_total_m, float datum_m, int sres, int margin,
                             int res) {
    Stratigraphy out;
    const std::size_t n = static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres);
    if (lem_strata.empty() || lem_strata.top_m.size() != n || uplift.size() != n) {
        return out;
    }
    out.layers = lem_strata.layers;
    out.res = res;
    out.top_m.resize(static_cast<std::size_t>(res) * static_cast<std::size_t>(res));
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t s = grid_index(x + margin, z + margin, sres);
            out.top_m[grid_index(x, z, res)] =
                datum_m + lem_strata.top_m[s] + uplift_total_m * uplift[s];
        }
    }
    return out;
}

} // namespace terrain
