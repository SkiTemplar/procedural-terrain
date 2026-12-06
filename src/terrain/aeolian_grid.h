#pragma once

// Utilidades internas del motor eólico (aeolian*.cpp): indexado de grids
// cuadrados, vecindad de 8 y barrido de envolventes a lo largo del viento.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

namespace terrain::aeolian::grid {

inline constexpr float kDegToRad = 3.14159265f / 180.0f;

inline std::size_t at(int x, int z, int res) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
         + static_cast<std::size_t>(x);
}

inline int wrap(int v, int res) {
    const int m = v % res;
    return m < 0 ? m + res : m;
}

inline std::vector<int> iota_rows(int res) {
    std::vector<int> rows(static_cast<std::size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    return rows;
}

// Vecindad de 8: las 4 ortogonales primero, distancia relativa a la celda.
inline constexpr int kNbr = 8;
inline constexpr int kDx[kNbr] = {1, -1, 0, 0, 1, -1, 1, -1};
inline constexpr int kDz[kNbr] = {0, 0, 1, -1, 1, -1, -1, 1};
inline constexpr float kDist[kNbr] = {1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f,
                                      1.41421356f, 1.41421356f};
inline constexpr int kOpposite[kNbr] = {1, 0, 3, 2, 5, 4, 7, 6};

// Índices de las 8 vecinas periódicas de (x, z), en el orden de kDx/kDz.
inline void neighbours(int x, int z, int res, std::size_t (&out)[kNbr]) {
    const int xm = x == 0 ? res - 1 : x - 1;
    const int xp = x == res - 1 ? 0 : x + 1;
    const int zm = z == 0 ? res - 1 : z - 1;
    const int zp = z == res - 1 ? 0 : z + 1;
    out[0] = at(xp, z, res);
    out[1] = at(xm, z, res);
    out[2] = at(x, zp, res);
    out[3] = at(x, zm, res);
    out[4] = at(xp, zp, res);
    out[5] = at(xm, zm, res);
    out[6] = at(xp, zm, res);
    out[7] = at(xm, zp, res);
}

// Barrido de envolvente a lo largo de la dirección (dx, dz): env(p) =
// max(h(p), env(p − paso) − tanθ·|paso|), avanzando una celda por el eje
// mayor y desplazando la fracción correspondiente por el menor (lineal). Es
// la recta a θ desde cada cresta de barlovento.
struct Sweep {
    int res = 0;
    bool major_x = true;
    int step = 1;             // signo del avance por el eje mayor
    float minor_shift = 0.0f; // celdas por el menor por cada paso del mayor
    float drop = 0.0f;        // descenso de la envolvente por paso
};

inline Sweep make_sweep(int res, float cell_m, float dx, float dz, float tan_theta) {
    Sweep s;
    s.res = res;
    s.major_x = std::abs(dx) >= std::abs(dz);
    const float major = s.major_x ? dx : dz;
    const float minor = s.major_x ? dz : dx;
    s.step = major >= 0.0f ? 1 : -1;
    s.minor_shift = minor / std::max(std::abs(major), 1e-6f);
    s.drop = tan_theta * cell_m * std::sqrt(1.0f + s.minor_shift * s.minor_shift);
    return s;
}

inline std::size_t sweep_index(const Sweep& s, int major, int minor) {
    return s.major_x ? at(major, minor, s.res) : at(minor, major, s.res);
}

// Avanza una columna del barrido: `prev` es la envolvente de la columna de
// barlovento y `cur` recibe la de la actual. `mark(m, entrante, h)` recibe
// la envolvente que llega a cada celda antes de combinarla con su cota.
template <typename Height, typename Mark>
void sweep_column(const Sweep& s, bool periodic, const std::vector<float>& prev,
                  std::vector<float>& cur, const Height& h_at, const Mark& mark) {
    const int res = s.res;
    for (int m = 0; m < res; ++m) {
        const float src = static_cast<float>(m) - s.minor_shift;
        const float fl = std::floor(src);
        const float f = src - fl;
        int m0 = static_cast<int>(fl);
        int m1 = m0 + 1;
        if (periodic) {
            m0 = wrap(m0, res);
            m1 = wrap(m1, res);
        } else {
            m0 = std::clamp(m0, 0, res - 1);
            m1 = std::clamp(m1, 0, res - 1);
        }
        const float incoming = prev[static_cast<std::size_t>(m0)] * (1.0f - f)
                             + prev[static_cast<std::size_t>(m1)] * f - s.drop;
        const float h = h_at(m);
        mark(m, incoming, h);
        cur[static_cast<std::size_t>(m)] = std::max(h, incoming);
    }
}

} // namespace terrain::aeolian::grid
