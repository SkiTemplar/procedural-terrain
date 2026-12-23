#include "terrain/torrent_section.h"

#include "terrain/riverscape.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>

namespace terrain {

namespace {

constexpr std::uint32_t kNoNode = std::numeric_limits<std::uint32_t>::max();
// Pendiente de la lámina a partir de la que la sección es la de un torrente:
// de rápido a cascada (Rosgen A: 4-10 %; cascada, > 16 %).
constexpr float kTorrentSlopeLo = 0.10f;
constexpr float kTorrentSlopeHi = 0.25f;
constexpr int kSlopeReach = 4;       // celdas de eje a cada lado para medirla
constexpr int kAxisPasses = 10;      // difusión del eje (como river_ribbon)
constexpr float kAxisMaxShift = 0.9f; // celdas
constexpr int kLevelPasses = 2;      // difusión de la cota a lo largo del eje
constexpr float kMinDepthM = 0.35f;
constexpr float kMaxDepthM = 2.0f;
constexpr float kMaxSheetM = 2.5f;   // calado máximo, como en compute_hydrology
constexpr float kCoreCells = 1.5f;  // radio del hilo central (celdas)
constexpr float kEdgeDepthM = 0.15f; // calado en la orilla de la sección
constexpr float kBankM = 0.30f;      // resalte de la orilla sobre la lámina
constexpr float kWallTan = 5.0f;     // pared de garganta en roca (~79°)
constexpr int kWallCells = 2;        // celdas de pared que se retocan
constexpr float kMaxSillCutM = 6.0f; // umbral que un río corta para no secarse
constexpr int kEntrenchReach = 3;    // celdas
constexpr float kNotchM = 0.10f;      // la lámina repuesta va encajada, no sobre el suelo
constexpr float kSpillM = 0.5f;      // desnivel desde el que una orilla no contiene
constexpr float kLakeStepM = 0.05f;  // desnivel imposible dentro de un lago
constexpr float kIsletM = 1.5f;      // resalte de un pilar suelto entre cauces

struct Axis {
    std::vector<std::size_t> cell;
    std::vector<std::uint32_t> receiver;
    std::vector<std::uint32_t> donor; // el de más caudal
    std::vector<glm::vec2> pos;       // m
    std::vector<float> level;         // cota de la lámina (m)
    std::vector<float> depth;         // calado en el eje (m)
    std::vector<float> torrent;       // peso [0, 1] por pendiente
};

// Punto del eje más cercano a una celda.
struct Foot {
    float dist = std::numeric_limits<float>::max();
    float half_w = 0.0f;
    float level = 0.0f;
    float depth = 0.0f;
    float torrent = 0.0f;
    std::uint8_t whitewater = 0;
};

Axis build_axis(const Heightfield& hf, const Hydrology& out,
                const std::vector<std::size_t>& order,
                const std::vector<std::size_t>& downstream, const TorrentParams& p) {
    Axis a;
    std::vector<std::uint32_t> node_of(out.flow.size(), kNoNode);
    for (const std::size_t i : order) { // de cumbre a mar
        if (out.flow[i] < p.river_threshold || out.flow[i] >= p.trunk_flow || out.lake[i]
            || std::isnan(out.water_level[i]) || out.water_level[i] <= p.sea_level + kBankM) {
            continue;
        }
        node_of[i] = static_cast<std::uint32_t>(a.cell.size());
        a.cell.push_back(i);
    }
    const std::size_t n = a.cell.size();
    const auto res = static_cast<std::size_t>(hf.resolution());
    a.receiver.assign(n, kNoNode);
    a.donor.assign(n, kNoNode);
    for (std::size_t k = 0; k < n; ++k) {
        const std::size_t i = a.cell[k];
        a.pos.push_back({hf.world_x(static_cast<int>(i % res)), hf.world_z(static_cast<int>(i / res))});
        a.level.push_back(out.water_level[i]);
        a.depth.push_back(std::clamp(out.water_level[i] - hf.data()[i], kMinDepthM, kMaxDepthM));
        if (downstream[i] == kNoDownstream || node_of[downstream[i]] == kNoNode) {
            continue;
        }
        const std::uint32_t r = node_of[downstream[i]];
        a.receiver[k] = r;
        if (a.donor[r] == kNoNode || out.flow[i] > out.flow[a.cell[a.donor[r]]]) {
            a.donor[r] = static_cast<std::uint32_t>(k);
        }
    }
    return a;
}

// Media 1-2-1 a lo largo de la cadena principal, con los extremos fijos.
template <typename T, typename Limit>
void smooth_chain(const Axis& a, std::vector<T>& v, int passes, Limit limit) {
    std::vector<T> next(v.size());
    for (int pass = 0; pass < passes; ++pass) {
        for (std::size_t k = 0; k < v.size(); ++k) {
            const std::uint32_t r = a.receiver[k];
            const std::uint32_t d = a.donor[k];
            next[k] = r == kNoNode || d == kNoNode
                ? v[k] : limit(k, 0.25f * v[r] + 0.5f * v[k] + 0.25f * v[d]);
        }
        std::swap(v, next);
    }
}

void smooth_axis(Axis& a, float cell_m) {
    const std::vector<glm::vec2> origin = a.pos;
    const float max_shift = kAxisMaxShift * cell_m;
    smooth_chain(a, a.pos, kAxisPasses, [&](std::size_t k, glm::vec2 q) {
        const glm::vec2 shift = q - origin[k];
        const float len = glm::length(shift);
        return len > max_shift ? origin[k] + shift * (max_shift / len) : q;
    });
    // El calado cambiaba de celda a celda y cada umbral se veía como una raya
    // clara de orilla a orilla.
    smooth_chain(a, a.depth, kAxisPasses, [](std::size_t, float q) { return q; });
    smooth_chain(a, a.level, kLevelPasses, [](std::size_t, float q) { return q; });
    // Los nodos van de cumbre a mar: una pasada deja la lámina monótona.
    for (std::size_t k = 0; k < a.cell.size(); ++k) {
        if (a.receiver[k] != kNoNode) {
            a.level[a.receiver[k]] = std::min(a.level[a.receiver[k]], a.level[k]);
        }
    }
}

void weigh_by_slope(Axis& a) {
    a.torrent.assign(a.cell.size(), 0.0f);
    for (std::size_t k = 0; k < a.cell.size(); ++k) {
        auto up = static_cast<std::uint32_t>(k);
        std::uint32_t down = up;
        float run = 0.0f;
        for (int s = 0; s < kSlopeReach && a.donor[up] != kNoNode; ++s) {
            run += glm::distance(a.pos[up], a.pos[a.donor[up]]);
            up = a.donor[up];
        }
        for (int s = 0; s < kSlopeReach && a.receiver[down] != kNoNode; ++s) {
            run += glm::distance(a.pos[down], a.pos[a.receiver[down]]);
            down = a.receiver[down];
        }
        if (run <= 0.0f) {
            continue;
        }
        const float t = std::clamp(((a.level[up] - a.level[down]) / run - kTorrentSlopeLo)
                                       / (kTorrentSlopeHi - kTorrentSlopeLo), 0.0f, 1.0f);
        a.torrent[k] = t * t * (3.0f - 2.0f * t);
    }
}

// Encaje: un torrente que cruza la ladera de lado se vaciaría por la orilla de
// abajo; corta su lecho hasta que las dos lo contienen. Nunca baja de la cota
// que ya tenía kEntrenchReach celdas más allá: el corte se cierra aguas abajo y
// no se arrastra a los tramos tendidos.
void entrench(Axis& a, const Heightfield& hf, const TorrentParams& p) {
    const int res = hf.resolution();
    const float cell = hf.cell_size();
    const auto ground = [&](glm::vec2 q) {
        const auto at = [&](float w) {
            return static_cast<std::size_t>(std::clamp(
                static_cast<int>(std::lround((w - hf.world_x(0)) / cell)), 0, res - 1));
        };
        return p.uncarved[at(q.y) * static_cast<std::size_t>(res) + at(q.x)];
    };
    const std::vector<float> settled = a.level;
    for (std::size_t k = 0; k < a.cell.size(); ++k) {
        const std::uint32_t r = a.receiver[k];
        if (r == kNoNode) {
            continue;
        }
        if (a.torrent[k] > 0.0f) {
            std::uint32_t floor_node = r;
            for (int s = 1; s < kEntrenchReach && a.receiver[floor_node] != kNoNode; ++s) {
                floor_node = a.receiver[floor_node];
            }
            const glm::vec2 from = a.pos[a.donor[k] == kNoNode ? k : a.donor[k]];
            const glm::vec2 run = a.pos[r] - from;
            const glm::vec2 side = glm::vec2{-run.y, run.x} / std::max(glm::length(run), 1e-3f)
                                 * (std::max(cell, 0.5f * p.width_m[a.cell[k]]) + cell);
            const float bank = std::min(ground(a.pos[k] + side), ground(a.pos[k] - side));
            const float held = std::max(bank - kBankM, settled[floor_node]);
            a.level[k] -= a.torrent[k] * std::max(a.level[k] - held, 0.0f);
        }
        a.level[r] = std::min(a.level[r], a.level[k]);
    }
}

std::vector<Foot> nearest_feet(const Axis& a, const Heightfield& hf, const Hydrology& out,
                               std::span<const float> width_m) {
    const int res = hf.resolution();
    const float cell = hf.cell_size();
    std::vector<Foot> feet(hf.data().size());
    for (std::size_t k = 0; k < a.cell.size(); ++k) {
        const std::uint32_t r = a.receiver[k];
        if (r == kNoNode) {
            continue;
        }
        const float half_w = std::max(cell, 0.5f * width_m[a.cell[k]]);
        const int reach = static_cast<int>(std::ceil(half_w / cell)) + kWallCells + 1;
        const int cx = static_cast<int>(a.cell[k] % static_cast<std::size_t>(res));
        const int cz = static_cast<int>(a.cell[k] / static_cast<std::size_t>(res));
        const glm::vec2 ab = a.pos[r] - a.pos[k];
        const float len2 = std::max(glm::dot(ab, ab), 1e-6f);
        for (int z = std::max(cz - reach, 1); z <= std::min(cz + reach, res - 2); ++z) {
            for (int x = std::max(cx - reach, 1); x <= std::min(cx + reach, res - 2); ++x) {
                const glm::vec2 q = glm::vec2{hf.world_x(x), hf.world_z(z)} - a.pos[k];
                const float t = std::clamp(glm::dot(q, ab) / len2, 0.0f, 1.0f);
                const float dist = glm::distance(q, t * ab);
                Foot& f = feet[static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                               + static_cast<std::size_t>(x)];
                if (dist >= f.dist) {
                    continue;
                }
                f = {dist, half_w, std::lerp(a.level[k], a.level[r], t),
                     std::lerp(a.depth[k], a.depth[r], t),
                     std::lerp(a.torrent[k], a.torrent[r], t), out.whitewater[a.cell[k]]};
            }
        }
    }
    return feet;
}

// Red de cauces como cadenas: cada una va de su nacimiento a la confluencia
// donde entra en una mayor.
struct Chains {
    std::vector<std::uint8_t> is_axis;  // por celda
    std::vector<std::uint32_t> id;      // por celda
};

Chains name_chains(const Axis& a, std::size_t cells) {
    Chains c{std::vector<std::uint8_t>(cells, 0), std::vector<std::uint32_t>(cells, kNoNode)};
    // De mar a cumbre: el donante principal hereda la cadena de su receptora y
    // los demás empiezan la suya.
    for (std::size_t k = a.cell.size(); k-- > 0;) {
        const std::uint32_t r = a.receiver[k];
        c.is_axis[a.cell[k]] = 1;
        c.id[a.cell[k]] = r != kNoNode && a.donor[r] == k ? c.id[a.cell[r]]
                                                         : static_cast<std::uint32_t>(k);
    }
    return c;
}

// Celda de la red donde desemboca la cadena de `i` (kNoDownstream si en ninguna).
std::size_t chain_end(const Chains& c, const std::vector<std::size_t>& downstream,
                      std::size_t i) {
    std::size_t j = downstream[i];
    while (j != kNoDownstream && c.is_axis[j] != 0 && c.id[j] == c.id[i]) {
        j = downstream[j];
    }
    return j == kNoDownstream || c.is_axis[j] == 0 ? kNoDownstream : j;
}

// Celda, a `ring` celdas de `i`, de otro río mayor cuya lámina no queda por
// encima; la de menos caudal si hay varias (la de más arriba).
std::size_t touching_river(const Hydrology& out, const Chains& c, std::size_t i, int res,
                           int ring) {
    const int x = static_cast<int>(i % static_cast<std::size_t>(res));
    const int z = static_cast<int>(i / static_cast<std::size_t>(res));
    std::size_t best = kNoDownstream;
    for (int dz = -ring; dz <= ring; ++dz) {
        for (int dx = -ring; dx <= ring; ++dx) {
            const int nx = x + dx;
            const int nz = z + dz;
            if (std::max(std::abs(dx), std::abs(dz)) != ring || nx < 1 || nz < 1
                || nx >= res - 1 || nz >= res - 1) {
                continue;
            }
            const std::size_t j = static_cast<std::size_t>(nz) * static_cast<std::size_t>(res)
                                + static_cast<std::size_t>(nx);
            if (c.is_axis[j] == 0 || c.id[j] == c.id[i] || out.flow[j] <= out.flow[i]
                || out.water_level[j] > out.water_level[i]) {
                continue;
            }
            if (best == kNoDownstream || out.flow[j] < out.flow[best]) {
                best = j;
            }
        }
    }
    return best;
}

// Celda contigua a las dos, entre `i` y un río a dos celdas.
std::size_t stepping_cell(std::size_t i, std::size_t river, int res) {
    const auto w = static_cast<std::size_t>(res);
    return ((i / w + river / w) / 2) * w + (i % w + river % w) / 2;
}

// CAPTURA. Dos torrentes que se tocan no corren en paralelo: el tabique entre
// ellos se derrumba y el menor entra en el mayor ahí mismo. El D8 los llevaba
// pegados varias celdas y cada uno se pintaba con su cinta. También los que
// llegan a la misma confluencia separados por una sola celda: el pilar que
// dejaban en medio lo rompe el menor. El tramo sobrante deja de ser cauce
// (caudal bajo el umbral) y `downstream` pasa a llevar el afluente al río que
// toca. Devuelve el orden de cumbre a mar con las celdas rotas en su sitio.
std::vector<std::size_t> capture_parallel_tributaries(const Axis& a, std::vector<float>& bed,
                                                      Hydrology& out,
                                                      const std::vector<std::size_t>& order,
                                                      std::vector<std::size_t>& downstream,
                                                      const TorrentParams& p, int res) {
    Chains c = name_chains(a, out.flow.size());
    std::vector<std::uint8_t> donors(out.flow.size(), 0); // cauces que entran en cada celda
    for (const std::uint32_t r : a.receiver) {
        if (r != kNoNode) {
            ++donors[a.cell[r]];
        }
    }
    std::vector<std::pair<std::size_t, std::size_t>> broken; // (celda, la que entra en ella)
    for (std::size_t k = 0; k < a.cell.size(); ++k) {
        const std::size_t i = a.cell[k];
        if (c.is_axis[i] == 0 || a.torrent[k] <= 0.0f || a.receiver[k] == kNoNode) {
            continue;
        }
        const std::size_t end = chain_end(c, downstream, i);
        if (end == kNoDownstream) {
            continue;
        }
        std::size_t river = touching_river(out, c, i, res, 1);
        std::size_t step = kNoDownstream;
        if (river != kNoDownstream) {
            // Solo si el afluente acaba en ese mismo río: el resto del tramo
            // no lleva agua a ningún otro sitio.
            if (river == downstream[i] || c.id[end] != c.id[river]) {
                continue;
            }
        } else {
            river = touching_river(out, c, i, res, 2);
            if (river == kNoDownstream || river == end
                || (c.id[end] != c.id[river] && chain_end(c, downstream, river) != end)) {
                continue;
            }
            step = stepping_cell(i, river, res);
            if (c.is_axis[step] != 0 && step != downstream[i]) {
                continue;
            }
            const float level = 0.5f * (out.water_level[i] + out.water_level[river]);
            if (out.lake[step] || p.uncarved[step] <= p.sea_level
                || bed[step] - level > kMaxSillCutM) {
                continue;
            }
        }
        // El tramo sobrante no se abandona si otro cauce desemboca en él.
        bool shared = false;
        for (std::size_t q = downstream[i]; q != end && !shared; q = downstream[q]) {
            shared = donors[q] > 1;
        }
        if (shared) {
            continue;
        }
        ++donors[river];
        for (std::size_t q = downstream[i]; q != end; q = downstream[q]) {
            c.is_axis[q] = 0;
            out.flow[q] = std::min(out.flow[q], 0.5f * p.river_threshold);
        }
        if (step == kNoDownstream) {
            downstream[i] = river;
            continue;
        }
        downstream[i] = step;
        downstream[step] = river;
        out.flow[step] = std::nextafter(out.flow[i], std::numeric_limits<float>::max());
        out.water_level[step] = 0.5f * (out.water_level[i] + out.water_level[river]);
        out.whitewater[step] = out.whitewater[i];
        bed[step] = std::min(bed[step], out.water_level[step] - kMinDepthM);
        broken.emplace_back(step, i);
    }
    std::vector<std::size_t> after(broken.empty() ? 0 : out.flow.size(), kNoDownstream);
    std::vector<std::uint8_t> moved(after.size(), 0);
    for (const auto& [step, from] : broken) {
        after[from] = step;
        moved[step] = 1;
    }
    if (broken.empty()) {
        return order;
    }
    std::vector<std::size_t> fixed;
    fixed.reserve(order.size());
    for (const std::size_t i : order) {
        if (moved[i] != 0) {
            continue;
        }
        fixed.push_back(i);
        if (after[i] != kNoDownstream) {
            fixed.push_back(after[i]);
        }
    }
    return fixed;
}

// Ningún río sube aguas abajo: donde las costuras entre pasadas lo dejaban
// así, la celda baja con su lecho a la cota de la que viene.
void drop_uphill_water(Heightfield& hf, Hydrology& out, const std::vector<std::size_t>& order,
                       const std::vector<std::size_t>& downstream, const TorrentParams& p) {
    auto& bed = hf.data();
    for (const std::size_t i : order) {
        const std::size_t d = downstream[i];
        if (d == kNoDownstream || out.flow[i] < p.river_threshold || out.flow[i] >= p.trunk_flow
            || out.flow[d] >= p.trunk_flow || out.lake[d] || std::isnan(out.water_level[i])
            || std::isnan(out.water_level[d]) || out.water_level[d] <= out.water_level[i]) {
            continue;
        }
        out.water_level[d] = std::max(out.water_level[i], p.sea_level);
        bed[d] = std::min(bed[d], out.water_level[d] - kEdgeDepthM);
    }
}

// Recorre las 8 vecinas de cada celda interior.
template <typename Visit>
void each_cell(int res, Visit visit) {
    const auto stride = static_cast<std::ptrdiff_t>(res);
    const std::array<std::ptrdiff_t, 8> around{-stride - 1, -stride, -stride + 1, -1,
                                               1, stride - 1, stride, stride + 1};
    for (int z = 1; z < res - 1; ++z) {
        for (int x = 1; x < res - 1; ++x) {
            visit(static_cast<std::size_t>(z * stride + x), around);
        }
    }
}

// Pilares: la celda suelta que los discos de dos tramos dejaron en pie entre
// cauces no se sostiene; se queda a la altura de la más alta de sus vecinas.
void topple_islets(Heightfield& hf, const Hydrology& out, const TorrentParams& p) {
    auto& bed = hf.data();
    each_cell(hf.resolution(), [&](std::size_t i, const auto& around) {
        if (bed[i] <= p.sea_level || !std::isnan(out.water_level[i])) {
            return;
        }
        float top = -std::numeric_limits<float>::max();
        bool carved = false;
        for (const std::ptrdiff_t o : around) {
            const std::size_t j = i + static_cast<std::size_t>(o);
            top = std::max(top, bed[j]);
            carved = carved || bed[j] < p.uncarved[j];
        }
        if (carved && bed[i] - top > kIsletM) {
            bed[i] = top;
        }
    });
}

// Orillas: repone la roca que el tallado de un cauce quitó a la presa de un lago
// o al tabique que separa dos corrientes a distinta cota. Nunca por encima del
// terreno sin tallar.
void restore_banks(Heightfield& hf, Hydrology& out, const std::vector<std::size_t>& downstream,
                   const TorrentParams& p) {
    auto& bed = hf.data();
    // Una celda del vaso que ya lleva la lámina de un río más bajo es del río.
    std::vector<std::size_t> drained;
    each_cell(hf.resolution(), [&](std::size_t i, const auto& around) {
        const bool lower = out.lake[i] != 0
            && std::ranges::any_of(around, [&](std::ptrdiff_t o) {
                   const std::size_t j = i + static_cast<std::size_t>(o);
                   return out.lake[j] != 0 && out.water_level[j] - out.water_level[i] > kLakeStepM;
               });
        if (lower) {
            drained.push_back(i);
        }
    });
    for (const std::size_t i : drained) {
        out.lake[i] = 0;
    }
    std::vector<std::uint8_t> outlet(bed.size(), 0);
    std::vector<float> spill(bed.size(), std::numeric_limits<float>::quiet_NaN());
    for (std::size_t i = 0; i < bed.size(); ++i) {
        if (out.lake[i] && downstream[i] != kNoDownstream) {
            outlet[downstream[i]] = 1;
        }
    }
    // Cota por la que cada celda mojada se derrama: la más baja del agua que
    // toca; un lago está en equilibrio y es la suya.
    each_cell(hf.resolution(), [&](std::size_t i, const auto& around) {
        spill[i] = out.water_level[i];
        if (std::isnan(spill[i]) || out.lake[i]) {
            return;
        }
        for (const std::ptrdiff_t o : around) {
            const float w = out.water_level[i + static_cast<std::size_t>(o)];
            spill[i] = std::isnan(w) ? spill[i] : std::min(spill[i], w);
        }
    });
    each_cell(hf.resolution(), [&](std::size_t i, const auto& around) {
        if (out.lake[i] || out.flow[i] >= p.trunk_flow || p.uncarved[i] <= p.sea_level) {
            return;
        }
        float lake = -std::numeric_limits<float>::max();
        float need = lake;
        for (const std::ptrdiff_t o : around) {
            const std::size_t j = i + static_cast<std::size_t>(o);
            if (!std::isnan(spill[j])) {
                need = std::max(need, spill[j]);
                lake = out.lake[j] ? std::max(lake, spill[j]) : lake;
            }
        }
        if (!std::isnan(out.water_level[i]) && bed[i] > out.water_level[i]) {
            if (out.flow[i] >= p.river_threshold) {
                bed[i] = out.water_level[i] - kEdgeDepthM;
            } else {
                out.water_level[i] = std::numeric_limits<float>::quiet_NaN();
                out.whitewater[i] = 0;
            }
        }
        const bool wet = !std::isnan(out.water_level[i]);
        if (!wet) {
            if (need - bed[i] > kSpillM) {
                bed[i] = std::max(bed[i], std::min(need + kBankM, p.uncarved[i]));
            }
            return;
        }
        if (lake - out.water_level[i] <= kSpillM) {
            return;
        }
        if (outlet[i]) { // vertedero: el río nace a la cota del lago
            bed[i] = std::max(bed[i], std::min(lake - kMinDepthM, p.uncarved[i]));
            out.water_level[i] = std::max(out.water_level[i],
                                          std::min(lake, bed[i] + kMinDepthM));
        } else if (out.flow[i] < p.river_threshold && p.uncarved[i] >= lake) {
            bed[i] = std::min(lake + kBankM, p.uncarved[i]);
            out.water_level[i] = std::numeric_limits<float>::quiet_NaN();
            out.whitewater[i] = 0;
        }
    });
}

// Celdas de la garganta del río alóctono (dos celdas más que su semiancho): su
// lámina es una sola, de pared a pared, y ningún afluente la retoca.
std::vector<std::uint8_t> trunk_gorge(const Hydrology& out, const TorrentParams& p, int res,
                                      float cell) {
    std::vector<std::uint8_t> gorge(out.flow.size(), 0);
    if (!std::isfinite(p.trunk_flow)) {
        return gorge;
    }
    for (std::size_t i = 0; i < gorge.size(); ++i) {
        if (out.flow[i] < p.trunk_flow) {
            continue;
        }
        const int reach = static_cast<int>(std::ceil(0.5f * p.width_m[i] / cell)) + 2;
        const int cx = static_cast<int>(i % static_cast<std::size_t>(res));
        const int cz = static_cast<int>(i / static_cast<std::size_t>(res));
        for (int z = std::max(cz - reach, 0); z <= std::min(cz + reach, res - 1); ++z) {
            for (int x = std::max(cx - reach, 0); x <= std::min(cx + reach, res - 1); ++x) {
                gorge[static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                      + static_cast<std::size_t>(x)] = 1;
            }
        }
    }
    return gorge;
}

// ¿Hay agua más baja que `level` en alguna de las 8 vecinas?
bool beside_lower_water(const Hydrology& out, std::size_t i, int res, float level) {
    const auto w = static_cast<std::ptrdiff_t>(res);
    const std::array<std::ptrdiff_t, 8> around{-w - 1, -w, -w + 1, -1, 1, w - 1, w, w + 1};
    return std::ranges::any_of(around, [&](std::ptrdiff_t o) {
        return out.water_level[i + static_cast<std::size_t>(o)] < level; // NaN: falso
    });
}

} // namespace

void rewet_dry_reaches(Heightfield& hf, Hydrology& out, const std::vector<std::size_t>& order,
                       const std::vector<std::size_t>& downstream, const TorrentParams& p) {
    auto& bed = hf.data();
    for (const std::size_t i : order) {
        const std::size_t d = downstream[i];
        if (d == kNoDownstream || out.flow[i] < p.river_threshold || out.flow[i] >= p.trunk_flow
            || std::isnan(out.water_level[i]) || !std::isnan(out.water_level[d])
            || p.uncarved[d] <= p.sea_level || bed[d] - out.water_level[i] > kMaxSillCutM) {
            continue;
        }
        out.water_level[d] = std::max(std::min(out.water_level[i], bed[d] - kNotchM), p.sea_level);
        out.whitewater[d] = std::min(out.whitewater[i], std::uint8_t{1});
        bed[d] = std::min(bed[d], out.water_level[d] - kMinDepthM);
    }
}

void shape_torrent_sections(Heightfield& hf, Hydrology& out,
                            const std::vector<std::size_t>& summit_to_sea,
                            std::vector<std::size_t> downstream, const TorrentParams& p) {
    const float cell = hf.cell_size();
    rewet_dry_reaches(hf, out, summit_to_sea, downstream, p);
    drop_uphill_water(hf, out, summit_to_sea, downstream, p);
    Axis axis = build_axis(hf, out, summit_to_sea, downstream, p);
    if (axis.cell.empty()) {
        return;
    }
    weigh_by_slope(axis);
    const std::vector<std::size_t> order = capture_parallel_tributaries(
        axis, hf.data(), out, summit_to_sea, downstream, p, hf.resolution());
    axis = build_axis(hf, out, order, downstream, p);
    smooth_axis(axis, cell);
    weigh_by_slope(axis);
    entrench(axis, hf, p);
    const std::vector<Foot> feet = nearest_feet(axis, hf, out, p.width_m);

    const std::vector<std::uint8_t> gorge = trunk_gorge(out, p, hf.resolution(), cell);

    auto& bed = hf.data();
    for (std::size_t i = 0; i < bed.size(); ++i) {
        const Foot& f = feet[i];
        const float wet_edge = f.half_w + 0.5f * cell;
        // El hilo central del cauce va siempre abierto, también en llano: el
        // tallado seguía el D8 y, en diagonal, las celdas de los lados quedaban
        // más altas que la lámina y la tapaban a trozos.
        const bool core = gorge[i] == 0 && f.dist <= std::min(wet_edge, kCoreCells * cell);
        if ((f.torrent <= 0.0f && !core) || f.dist > wet_edge + static_cast<float>(kWallCells) * cell
            || out.lake[i] || out.flow[i] >= p.trunk_flow
            || p.uncarved[i] <= p.sea_level
            || out.water_level[i] <= p.sea_level + kBankM) { // boca: manda el mar
            continue;
        }
        if (f.dist <= wet_edge) {
            // Dentro del cauce: sección parabólica bajo una lámina horizontal.
            const float u = std::min(f.dist / wet_edge, 1.0f);
            const float target = f.level - std::max(f.depth * (1.0f - u * u), kEdgeDepthM);
            const float shaped = bed[i] > target ? target
                                                 : std::max(bed[i], std::min(target, p.uncarved[i]));
            bed[i] = std::lerp(bed[i], shaped, f.torrent);
            const float level = std::isnan(out.water_level[i])
                ? std::min(f.level, bed[i] + kMaxSheetM)
                : std::min(std::lerp(out.water_level[i], f.level, f.torrent),
                           bed[i] + kMaxSheetM);
            if (level > bed[i]) {
                out.water_level[i] = level;
                out.whitewater[i] = std::max(out.whitewater[i], f.whitewater);
            }
            if (core) {
                if (std::isnan(out.water_level[i])) {
                    if (beside_lower_water(out, i, hf.resolution(), f.level - kSpillM)) {
                        continue; // boca de un afluente: ahí manda el río mayor
                    }
                    out.water_level[i] = f.level;
                    out.whitewater[i] = f.whitewater;
                }
                const float u = std::min(f.dist / wet_edge, 1.0f);
                bed[i] = std::min(bed[i], out.water_level[i]
                                              - std::max(f.depth * (1.0f - u * u), kEdgeDepthM));
            }
            continue;
        }
        // Pared: ni más tendida de lo que aguanta la roca ni por debajo de la
        // lámina que contiene, salvo que el terreno virgen ya lo estuviera.
        const float top = f.level + kBankM + kWallTan * (f.dist - wet_edge);
        const float shaped = bed[i] > top
            ? top : std::max(bed[i], std::min(f.level + kBankM, p.uncarved[i]));
        bed[i] = std::lerp(bed[i], shaped, f.torrent);
        if (!std::isnan(out.water_level[i]) && f.torrent > 0.5f) {
            out.water_level[i] = std::numeric_limits<float>::quiet_NaN();
            out.whitewater[i] = 0;
        }
    }
    rewet_dry_reaches(hf, out, order, downstream, p);
    drop_uphill_water(hf, out, order, downstream, p);
    restore_banks(hf, out, downstream, p);
    topple_islets(hf, out, p);
}

} // namespace terrain
