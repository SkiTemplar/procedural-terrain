#include "terrain/lake_fill.h"

#include <algorithm>
#include <cstddef>
#include <queue>

namespace terrain {

namespace {

constexpr int kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int kDz[8] = {-1, -1, -1, 0, 0, 1, 1, 1};

} // namespace

void fill_pits(std::vector<float>& h, int res, const std::vector<std::uint8_t>& outlet) {
    struct Cell {
        float height;
        int x;
        int z;
    };
    struct Higher {
        bool operator()(const Cell& a, const Cell& b) const {
            return a.height > b.height;
        }
    };
    const auto idx = [res](int x, int z) {
        return static_cast<size_t>(z) * static_cast<size_t>(res) + static_cast<size_t>(x);
    };

    std::vector<bool> done(h.size(), false);
    std::priority_queue<Cell, std::vector<Cell>, Higher> open;
    if (outlet.empty()) {
        for (int x = 0; x < res; ++x) {
            for (const int z : {0, res - 1}) {
                open.push({h[idx(x, z)], x, z});
                done[idx(x, z)] = true;
            }
        }
        for (int z = 1; z < res - 1; ++z) {
            for (const int x : {0, res - 1}) {
                open.push({h[idx(x, z)], x, z});
                done[idx(x, z)] = true;
            }
        }
    } else {
        for (int z = 0; z < res; ++z) {
            for (int x = 0; x < res; ++x) {
                if (outlet[idx(x, z)]) {
                    open.push({h[idx(x, z)], x, z});
                    done[idx(x, z)] = true;
                }
            }
        }
    }
    while (!open.empty()) {
        const Cell c = open.top();
        open.pop();
        for (int n = 0; n < 8; ++n) {
            const int nx = c.x + kDx[n];
            const int nz = c.z + kDz[n];
            if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                continue;
            }
            const size_t ni = idx(nx, nz);
            if (done[ni]) {
                continue;
            }
            done[ni] = true;
            // Epsilon mínimo: solo para que el D8 desempate. Con 0.01 m/celda
            // las cuencas grandes acumulaban rampas artificiales de ~1 m que
            // la bicúbica luego amplificaba.
            h[ni] = std::max(h[ni], c.height + 0.0005f);
            open.push({h[ni], nx, nz});
        }
    }
}

// Con relleno en cada paso la meseta es casi toda llanos epsilon y la cola de
// prioridad solo ve el frente: la celda que queda dentro de una depresión o
// de un llano se resuelve en la cola FIFO.
void fill_pits_fifo(std::vector<float>& h, int res, const std::vector<std::uint8_t>& outlet) {
    constexpr float kEps = 0.0005f; // el de fill_pits
    struct Cell {
        float height;
        std::uint32_t i;
    };
    struct Higher {
        bool operator()(const Cell& a, const Cell& b) const { return a.height > b.height; }
    };
    std::vector<std::uint8_t> done(h.size(), 0);
    std::priority_queue<Cell, std::vector<Cell>, Higher> open;
    std::queue<std::uint32_t> pit;
    const auto last = static_cast<std::uint32_t>(res - 1);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(h.size()); ++i) {
        const std::uint32_t x = i % static_cast<std::uint32_t>(res);
        const std::uint32_t z = i / static_cast<std::uint32_t>(res);
        const bool seed = outlet.empty() ? (x == 0 || z == 0 || x == last || z == last)
                                         : outlet[i] != 0;
        if (seed) {
            open.push({h[i], i});
            done[i] = 1;
        }
    }
    while (!open.empty() || !pit.empty()) {
        std::uint32_t c = 0;
        if (!pit.empty()) {
            c = pit.front();
            pit.pop();
        } else {
            c = open.top().i;
            open.pop();
        }
        const int cx = static_cast<int>(c % static_cast<std::uint32_t>(res));
        const int cz = static_cast<int>(c / static_cast<std::uint32_t>(res));
        for (int k = 0; k < 8; ++k) {
            const int nx = cx + kDx[k];
            const int nz = cz + kDz[k];
            if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                continue;
            }
            const auto ni = static_cast<std::uint32_t>(nz * res + nx);
            if (done[ni]) {
                continue;
            }
            done[ni] = 1;
            if (h[ni] <= h[c] + kEps) {
                h[ni] = h[c] + kEps;
                pit.push(ni);
            } else {
                open.push({h[ni], ni});
            }
        }
    }
}

} // namespace terrain
