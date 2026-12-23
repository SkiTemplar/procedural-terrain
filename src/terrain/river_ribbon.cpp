#include "terrain/river_ribbon.h"

#include "terrain/hydraulic_geometry.h"
#include "terrain/world_recipe.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <limits>
#include <numeric>

namespace terrain {

namespace {

constexpr int kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int kDz[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
// Tramo para la pendiente de la lámina (celdas a cada lado del eje).
constexpr int kSlopeReachCells = 8;
constexpr float kPoolSpacingWidths = 6.0f;
constexpr float kPoolRiffleAmp = 0.30f;

// Grafo del eje: celdas con lámina de río (no lago) y caudal de río. La
// receptora es la vecina de MENOS caudal entre las que tienen más que la
// propia: el caudal crece en cada paso del D8, así que esa es la siguiente
// celda de la cadena. (Con la de más caudal, en una curva cerrada el eje
// atajaba por la vecina de dos pasos más abajo y dejaba celdas sueltas, sin
// donante, con la lámina cortada.) El donante principal es la celda de más
// caudal que la tiene por receptora.
struct AxisGraph {
    std::vector<std::size_t> cell;        // índice de muestra por nodo
    std::vector<std::uint32_t> node_of;   // por muestra: nodo o kNone
    std::vector<std::uint32_t> receiver;
    std::vector<std::uint32_t> donor;
};

bool river_water(const TerrainData& data, std::size_t i) {
    const auto& hydro = data.hydrology;
    return !std::isnan(hydro.water_level[i]) && !hydro.lake[i]
        && hydro.water_level[i] > data.config.sea_level + 0.05f;
}

AxisGraph build_axis(const TerrainData& data) {
    const int res = data.height.resolution();
    const auto& flow = data.hydrology.flow;
    const float threshold = data.config.river_flow_threshold
                          * static_cast<float>(res) * static_cast<float>(res)
                          / (1024.0f * 1024.0f);
    AxisGraph g;
    g.node_of.assign(flow.size(), kNone);
    for (std::size_t i = 0; i < flow.size(); ++i) {
        if (flow[i] >= threshold && river_water(data, i)) {
            g.node_of[i] = static_cast<std::uint32_t>(g.cell.size());
            g.cell.push_back(i);
        }
    }
    g.receiver.assign(g.cell.size(), kNone);
    g.donor.assign(g.cell.size(), kNone);
    for (std::size_t k = 0; k < g.cell.size(); ++k) {
        const std::size_t i = g.cell[k];
        const int x = static_cast<int>(i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(res));
        float best = std::numeric_limits<float>::max();
        for (int d = 0; d < 8; ++d) {
            const int nx = x + kDx[d];
            const int nz = z + kDz[d];
            if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                continue;
            }
            const std::size_t j = static_cast<std::size_t>(nz) * res + nx;
            if (g.node_of[j] != kNone && flow[j] > flow[i] && flow[j] < best) {
                best = flow[j];
                g.receiver[k] = g.node_of[j];
            }
        }
    }
    for (std::size_t k = 0; k < g.cell.size(); ++k) {
        const std::uint32_t r = g.receiver[k];
        if (r != kNone && (g.donor[r] == kNone || flow[g.cell[k]] > flow[g.cell[g.donor[r]]])) {
            g.donor[r] = static_cast<std::uint32_t>(k);
        }
    }
    return g;
}

// Difusión del eje a lo largo de su cadena: borra los quiebros de 45° del D8
// sin mezclar ríos (cada nodo solo ve a su receptora y a su donante
// principal; el afluente se ancla en la celda de confluencia).
std::vector<glm::vec2> smooth_axis(const TerrainData& data, const AxisGraph& g) {
    const auto& hf = data.height;
    const int res = hf.resolution();
    const float max_shift = kRibbonMaxShift * hf.cell_size();
    std::vector<glm::vec2> p0(g.cell.size());
    for (std::size_t k = 0; k < g.cell.size(); ++k) {
        const int x = static_cast<int>(g.cell[k] % static_cast<std::size_t>(res));
        const int z = static_cast<int>(g.cell[k] / static_cast<std::size_t>(res));
        p0[k] = {hf.world_x(x), hf.world_z(z)};
    }
    std::vector<glm::vec2> p = p0;
    std::vector<glm::vec2> next(p.size());
    for (int pass = 0; pass < kRibbonSmoothPasses; ++pass) {
        for (std::size_t k = 0; k < p.size(); ++k) {
            const std::uint32_t r = g.receiver[k];
            const std::uint32_t d = g.donor[k];
            if (r == kNone || d == kNone) {
                next[k] = p[k]; // nacimiento o salida: extremo fijo
                continue;
            }
            glm::vec2 q = 0.25f * p[r] + 0.5f * p[k] + 0.25f * p[d];
            const glm::vec2 shift = q - p0[k];
            const float len = glm::length(shift);
            if (len > max_shift) {
                q = p0[k] + shift * (max_shift / len);
            }
            next[k] = q;
        }
        std::swap(p, next);
    }
    return p;
}

// Semiancho de la lámina en un nodo del eje: anchura de cauce lleno con la
// pendiente de la lámina en ±kSlopeReachCells, la fracción de llenado y el
// tope del semiancho tallado (con su suelo de una celda).
float node_half_width(const TerrainData& data, const AxisGraph& g, std::size_t k) {
    const float cell = data.height.cell_size();
    const auto& wl = data.hydrology.water_level;
    std::uint32_t up = static_cast<std::uint32_t>(k);
    std::uint32_t down = up;
    int n_up = 0;
    int n_down = 0;
    while (n_up < kSlopeReachCells && g.donor[up] != kNone) {
        up = g.donor[up];
        ++n_up;
    }
    while (n_down < kSlopeReachCells && g.receiver[down] != kNone) {
        down = g.receiver[down];
        ++n_down;
    }
    const float span = std::max(static_cast<float>(n_up + n_down), 1.0f) * cell;
    const float slope = std::max(0.0f, wl[g.cell[up]] - wl[g.cell[down]]) / span;
    const float q_bf = hydraulics::bankfull_discharge_m3s(data.hydrology.flow[g.cell[k]]
                                                          * cell * cell);
    const float w_bf = hydraulics::bankfull_width_m(q_bf, slope);
    const float carved = 0.95f * std::max(cell, 0.5f * w_bf);
    return std::min(std::max(kRibbonFillFrac * 0.5f * w_bf, kRibbonMinHalfM), carved);
}

// Pozas y rápidos: el cauce se ensancha y se estrecha cada 5-7 anchuras
// (Leopold, Wolman y Miller 1964). Suma de dos ondas a lo largo del eje, con la
// distancia medida desde el nacimiento de cada cadena.
std::vector<float> pool_riffle(const TerrainData& data, const AxisGraph& g,
                               const std::vector<float>& half) {
    std::vector<std::uint32_t> by_flow(g.cell.size());
    std::iota(by_flow.begin(), by_flow.end(), 0u);
    std::ranges::stable_sort(by_flow, [&](std::uint32_t a, std::uint32_t b) {
        return data.hydrology.flow[g.cell[a]] < data.hydrology.flow[g.cell[b]];
    });
    std::vector<float> phase(g.cell.size(), 0.0f); // recorrido en ciclos
    std::vector<float> factor(g.cell.size(), 1.0f);
    const float cell = data.height.cell_size();
    for (const std::uint32_t k : by_flow) {
        if (g.donor[k] != kNone) {
            const float width = 2.0f * std::max(half[k], cell);
            phase[k] = phase[g.donor[k]] + 1.2f * cell / (kPoolSpacingWidths * width);
        } else {
            phase[k] = static_cast<float>(g.cell[k] % 97u) / 97.0f;
        }
        const float t = 6.2831853f * phase[k];
        factor[k] = 1.0f + kPoolRiffleAmp * (0.65f * std::sin(t) + 0.35f * std::sin(2.37f * t));
    }
    return factor;
}

// Distancia con signo al tramo a→b (positivo a la izquierda de a→b) y su
// valor absoluto.
glm::vec2 signed_offset(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
    const glm::vec2 ab = b - a;
    const float len2 = std::max(glm::dot(ab, ab), 1e-6f);
    const float t = std::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
    const glm::vec2 d = p - (a + t * ab);
    const float side = ab.x * d.y - ab.y * d.x >= 0.0f ? 1.0f : -1.0f;
    const float dist = glm::length(d);
    return {side * dist, dist};
}

// Lámina de una muestra respecto al eje: desvío con signo y semiancho.
struct AxisHit {
    float lateral = 0.0f;
    float half_width = 0.0f; // 0 = sin tramo de eje cerca
};

// Tramo de eje más cercano a `p` entre los que nacen a kRibbonSearchCells o
// menos del nodo `source`. Se busca en la rejilla y no a lo largo de la cadena
// de `source`: junto a una confluencia o a un nodo sin donante el tramo más
// cercano es de otra cadena.
AxisHit nearest_segment(const AxisGraph& g, const std::vector<glm::vec2>& axis,
                        const std::vector<float>& half, int res, std::uint32_t source,
                        glm::vec2 p) {
    const int cx = static_cast<int>(g.cell[source] % static_cast<std::size_t>(res));
    const int cz = static_cast<int>(g.cell[source] / static_cast<std::size_t>(res));
    AxisHit hit;
    float best = std::numeric_limits<float>::max();
    for (int z = std::max(cz - kRibbonSearchCells, 0);
         z <= std::min(cz + kRibbonSearchCells, res - 1); ++z) {
        for (int x = std::max(cx - kRibbonSearchCells, 0);
             x <= std::min(cx + kRibbonSearchCells, res - 1); ++x) {
            const std::uint32_t k = g.node_of[static_cast<std::size_t>(z) * res + x];
            if (k == kNone || g.receiver[k] == kNone) {
                continue;
            }
            const std::uint32_t r = g.receiver[k];
            const glm::vec2 o = signed_offset(p, axis[k], axis[r]);
            if (o.y < best) {
                best = o.y;
                hit = {o.x, 0.5f * (half[k] + half[r])};
            }
        }
    }
    return hit;
}

// Suma a la sección las celdas secas que la tocan: son vértices de su orilla,
// y con cinta el agua se recortaría entre ellas y el cauce.
void add_dry_bank(const TerrainData& data, std::vector<std::uint8_t>& section) {
    const int res = data.height.resolution();
    const std::vector<std::uint8_t> wet = section;
    for (std::size_t i = 0; i < wet.size(); ++i) {
        if (!wet[i]) {
            continue;
        }
        const int x = static_cast<int>(i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(res));
        for (int d = 0; d < 8; ++d) {
            const int nx = x + kDx[d];
            const int nz = z + kDz[d];
            if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                continue;
            }
            const std::size_t j = static_cast<std::size_t>(nz) * res + nx;
            if (std::isnan(data.hydrology.water_level[j])) {
                section[j] = 1;
            }
        }
    }
}

// Cauce del río alóctono encajonado (WorldRecipe::exterior_inflow): el agua
// ocupa la sección entera, de pared a pared, y se pinta sin cinta. Son las
// celdas de río a menos de un semiancho de régimen del eje troncal y a su
// misma cota: un afluente deja de estar en la sección en cuanto sube.
std::vector<std::uint8_t> trunk_section(const TerrainData& data, const AxisGraph& g) {
    const auto& hydro = data.hydrology;
    std::vector<std::uint8_t> section(hydro.flow.size(), 0);
    if (!recipe_for(data.config.world).exterior_inflow) {
        return section;
    }
    const int res = data.height.resolution();
    const float cell = data.height.cell_size();
    const float trunk_flow =
        kTrunkFlowFrac * *std::max_element(hydro.flow.begin(), hydro.flow.end());
    for (const std::size_t i : g.cell) {
        if (hydro.flow[i] < trunk_flow) {
            continue;
        }
        const float q = hydraulics::bankfull_discharge_m3s(hydro.flow[i] * cell * cell);
        const int radius =
            static_cast<int>(std::ceil(0.5f * hydraulics::regime_width_m(q) / cell));
        const int x = static_cast<int>(i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(res));
        for (int nz = std::max(z - radius, 0); nz <= std::min(z + radius, res - 1); ++nz) {
            for (int nx = std::max(x - radius, 0); nx <= std::min(x + radius, res - 1); ++nx) {
                const std::size_t j = static_cast<std::size_t>(nz) * res + nx;
                const int dx = nx - x;
                const int dz = nz - z;
                if (dx * dx + dz * dz <= radius * radius && river_water(data, j)
                    && hydro.water_level[j] <= hydro.water_level[i] + kTrunkSectionRiseM) {
                    section[j] = 1;
                }
            }
        }
    }
    add_dry_bank(data, section);
    return section;
}

// Nodo de eje más cercano de cada muestra de río (y de su anillo de orilla
// seca, que también es vértice de la malla) por BFS: FIFO en orden de fila,
// determinista.
std::vector<std::uint32_t> nearest_nodes(const TerrainData& data, const AxisGraph& g) {
    const int res = data.height.resolution();
    std::vector<std::uint32_t> source(data.hydrology.flow.size(), kNone);
    std::deque<std::size_t> queue;
    for (std::size_t k = 0; k < g.cell.size(); ++k) {
        source[g.cell[k]] = static_cast<std::uint32_t>(k);
        queue.push_back(g.cell[k]);
    }
    while (!queue.empty()) {
        const std::size_t i = queue.front();
        queue.pop_front();
        if (!river_water(data, i)) {
            continue; // la orilla seca recibe nodo pero no lo propaga
        }
        const int x = static_cast<int>(i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(res));
        for (int d = 0; d < 8; ++d) {
            const int nx = x + kDx[d];
            const int nz = z + kDz[d];
            if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                continue;
            }
            const std::size_t j = static_cast<std::size_t>(nz) * res + nx;
            if (source[j] != kNone || data.hydrology.lake[j]) {
                continue;
            }
            source[j] = source[i];
            queue.push_back(j);
        }
    }
    return source;
}

} // namespace

RiverRibbon compute_river_ribbon(const TerrainData& data) {
    const auto& hf = data.height;
    const int res = hf.resolution();
    const std::size_t n = hf.data().size();
    RiverRibbon out;
    out.lateral_m.assign(n, 0.0f);
    out.half_width_m.assign(n, 0.0f);
    if (data.hydrology.water_level.size() != n || res < 3) {
        return out;
    }
    // Río aluvial en equilibrio: la lámina ya ocupa el cauce que construyó el
    // motor del mundo, de orilla a orilla; se pinta entera, sin cinta.
    if (recipe_for(data.config.world).graded_rivers) {
        return out;
    }
    const AxisGraph g = build_axis(data);
    if (g.cell.empty()) {
        return out;
    }
    const std::vector<glm::vec2> axis = smooth_axis(data, g);
    std::vector<float> half(g.cell.size());
    for (std::size_t k = 0; k < g.cell.size(); ++k) {
        half[k] = node_half_width(data, g, k);
    }
    const std::vector<float> factor = pool_riffle(data, g, half);
    for (std::size_t k = 0; k < half.size(); ++k) {
        half[k] = std::min(half[k] * factor[k], std::max(half[k], 0.95f * hf.cell_size()));
    }

    const std::vector<std::uint8_t> trunk = trunk_section(data, g);
    const std::vector<std::uint32_t> source = nearest_nodes(data, g);
    for (std::size_t i = 0; i < n; ++i) {
        // Lagos y remanso a cota de mar se pintan enteros.
        const bool other_water = !std::isnan(data.hydrology.water_level[i]) && !river_water(data, i);
        if (source[i] == kNone || other_water || trunk[i]) {
            continue;
        }
        const int x = static_cast<int>(i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(res));
        const glm::vec2 p{hf.world_x(x), hf.world_z(z)};
        // Un nodo aislado sin tramo cerca queda a 0: lámina entera.
        const AxisHit hit = nearest_segment(g, axis, half, res, source[i], p);
        out.lateral_m[i] = hit.lateral;
        out.half_width_m[i] = hit.half_width;
    }
    return out;
}

} // namespace terrain
