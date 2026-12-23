#include "terrain/hydrology.h"

#include "terrain/hydraulic_geometry.h"
#include "terrain/river_mouth.h"
#include "terrain/riverscape.h"
#include "terrain/torrent_section.h"
#include "terrain/world_recipe.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <queue>
#include <vector>

namespace terrain {

namespace {

constexpr float kNoWater = std::numeric_limits<float>::quiet_NaN();
constexpr float kLakeEpsilon = 0.15f; // m de relleno para considerar lago
// Pendiente mínima del relleno (priority-flood+epsilon, Barnes 2014): sin
// ella las zonas rellenadas quedan planas, el D8 no encuentra vecino más
// bajo y la acumulación de flujo se corta — los ríos morían a trozos.
constexpr float kFillEpsilon = 0.0002f;
// Lámina a menos de esto sobre el mar = remanso fijado por el nivel del mar.
constexpr float kBackwaterPinM = 0.01f;
// Garganta máxima que el cauce talla bajo su lecho de flujo normal (vertederos
// y remanso): más hondo excavaba zanjas de paredes verticales en las laderas.
constexpr float kMaxGorgeCutM = 6.0f;
// Altura sobre la lámina a partir de la cual una celda es orilla y no cauce
// en un río aluvial en equilibrio (WorldRecipe::graded_rivers).
constexpr float kGradedBankM = 0.3f;
// Talud de reposo de la orilla aluvial (limo y arena): el corte vertical que
// deja el tallado se desploma hasta él. Alcance del desplome desde el agua.
constexpr float kBankReposeTan = 0.6f;
constexpr int kBankCollapseCells = 12;
constexpr int kBankCollapseIterations = 40;
// Un lago de la llanura aluvial queda esto por encima de la lámina del río
// vecino (la lluvia local lo sostiene sobre el freático) y una charca menor
// que este tamaño no aguanta la estación seca.
constexpr float kLakePerchM = 0.3f;
constexpr int kMinTableLakeCells = 600;
// Tramo sobre el que se mide la pendiente que fija la anchura de un río
// alóctono (varias veces su anchura: la del valle, no la de un rellano).
constexpr float kTrunkSlopeReachM = 1000.0f;
// Pendiente máxima del lecho de ese río a escala de celda: la media del cañón es
// de 0.6 %; por encima de esto lo que hay es un umbral, no la pendiente del río.
constexpr float kTrunkMaxSlope = 0.01f;
// Calado mínimo que el remanso deja sobre el lecho más hondo que el cauce
// puede tallar (con 0.5 m la sección siempre lleva lámina, ver paso 3).
constexpr float kBackwaterMinSheetM = 0.5f;

struct Cell {
    float height;
    int x;
    int z;
};

struct HigherThan {
    bool operator()(const Cell& a, const Cell& b) const { return a.height > b.height; }
};

constexpr int kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int kDz[8] = {-1, -1, -1, 0, 0, 1, 1, 1};

// Priority-flood (Barnes 2014, versión simple): partiendo del borde, propaga
// hacia dentro elevando cada celda al menos al nivel de su vecino más bajo ya
// procesado. Devuelve la superficie "rellenada".
// `boundary` (opcional): muestras del borde que no son desagüe y lámina de los
// lagos que el borde corta.
std::vector<float> fill_depressions(const Heightfield& hf, const CropBoundary& boundary = {}) {
    const int res = hf.resolution();
    const auto idx = [res](int x, int z) {
        return static_cast<size_t>(z) * static_cast<size_t>(res) + static_cast<size_t>(x);
    };

    std::vector<float> filled(hf.data());
    std::vector<bool> processed(filled.size(), false);
    std::priority_queue<Cell, std::vector<Cell>, HigherThan> open;
    const std::vector<std::uint8_t>& sealed = boundary.sealed;
    bool honor_sealed = sealed.size() == filled.size();
    const bool pools = boundary.pool_level.size() == filled.size();
    const auto seed = [&](int x, int z) {
        if (honor_sealed && sealed[idx(x, z)]) {
            return;
        }
        if (pools) {
            filled[idx(x, z)] = std::max(filled[idx(x, z)], boundary.pool_level[idx(x, z)]);
        }
        open.push({filled[idx(x, z)], x, z});
        processed[idx(x, z)] = true;
    };
    const auto seed_border = [&] {
        for (int x = 0; x < res; ++x) {
            for (const int z : {0, res - 1}) {
                seed(x, z);
            }
        }
        for (int z = 1; z < res - 1; ++z) {
            for (const int x : {0, res - 1}) {
                seed(x, z);
            }
        }
    };
    seed_border();
    if (open.empty()) {
        // Un borde sellado entero no tiene salida: se ignora la máscara.
        honor_sealed = false;
        seed_border();
    }

    while (!open.empty()) {
        const Cell cell = open.top();
        open.pop();

        for (int n = 0; n < 8; ++n) {
            const int nx = cell.x + kDx[n];
            const int nz = cell.z + kDz[n];
            if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                continue;
            }
            const size_t ni = idx(nx, nz);
            if (processed[ni]) {
                continue;
            }
            processed[ni] = true;
            filled[ni] = std::max(filled[ni], cell.height + kFillEpsilon);
            open.push({filled[ni], nx, nz});
        }
    }
    return filled;
}

// Remanso en la desembocadura (backwater: Lamb 2012; Paola y Mohrig 1996).
// Cerca de la costa la lámina del río la fija el NIVEL DEL MAR, no el flujo
// normal sobre el lecho:
//  (a) ninguna lámina de río conectada al mar queda por debajo de él (el
//      francobordo dejaba la boca 0.45 m bajo el mar: el mar se metía en el
//      cauce como un escalón invertido);
//  (b) una boca colgada (lámina normal sobre el mar) se rebaja a cota de mar
//      a lo largo de la longitud de remanso L_b ≈ d_bf / S aguas arriba, con
//      un empalme suave (C1) con el flujo normal: sin escalón en la boca.
// Recorre el árbol D8 aguas arriba de cada boca; los afluentes que entran en
// el tramo reciben la misma rebaja a la misma distancia (sin escalón en la
// confluencia). El tallado posterior encaja el lecho bajo la lámina nueva,
// pero solo hasta `carve_floor(i)` (garganta máxima): la rebaja nunca deja la
// lámina por debajo de ese suelo + kBackwaterMinSheetM. Una boca sobre un
// escalón costero más alto que la garganta queda colgada lo que sobre, y la
// gradúa (o la respeta como cascada de acantilado) grade_coastal_knickzones.
template <typename IsRiver, typename DepthAt, typename FloorAt>
void apply_backwater(std::vector<float>& level, const Heightfield& hf,
                     const std::vector<float>& bed0, const Hydrology& out,
                     const std::vector<size_t>& downstream, float sea_level,
                     const IsRiver& is_river, const DepthAt& bankfull_depth,
                     const FloorAt& carve_floor) {
    constexpr size_t kNone = std::numeric_limits<size_t>::max();
    constexpr float kSlopeReachM = 300.0f; // tramo para la pendiente S
    constexpr float kMinBackwaterM = 200.0f;
    constexpr float kMaxBackwaterM = 1500.0f;
    constexpr float kMinReachSlope = 1e-4f;
    constexpr float kHangTolerance = 0.01f;
    const int res = hf.resolution();
    const float cell = hf.cell_size();
    const float inf = std::numeric_limits<float>::infinity();
    const auto step_m = [&](int d) {
        return cell * ((kDx[d] != 0 && kDz[d] != 0) ? 1.4142f : 1.0f);
    };
    const auto donor = [&](size_t c, int d) -> size_t {
        const int x = static_cast<int>(c % static_cast<size_t>(res)) + kDx[d];
        const int z = static_cast<int>(c / static_cast<size_t>(res)) + kDz[d];
        if (x < 0 || z < 0 || x >= res || z >= res) {
            return kNone;
        }
        const size_t j = static_cast<size_t>(z) * static_cast<size_t>(res)
                       + static_cast<size_t>(x);
        return (downstream[j] == c && is_river(j) && !out.lake[j]) ? j : kNone;
    };

    for (size_t i = 0; i < level.size(); ++i) {
        if (is_river(i) && !out.lake[i] && level[i] != inf && level[i] < sea_level) {
            level[i] = sea_level;
        }
    }

    std::vector<std::pair<size_t, float>> stack;
    for (size_t mouth = 0; mouth < level.size(); ++mouth) {
        if (!is_river(mouth) || out.lake[mouth] || level[mouth] == inf) {
            continue;
        }
        const size_t d = downstream[mouth];
        if (d != kNone && is_river(d)) {
            continue; // no es boca: el río sigue en tierra
        }
        const float hang = level[mouth] - sea_level;
        if (hang <= kHangTolerance) {
            continue;
        }
        // Pendiente del tramo final por el cauce principal (donante de más
        // caudal) a lo largo de ~300 m.
        size_t cur = mouth;
        float s = 0.0f;
        while (s < kSlopeReachM) {
            size_t best = kNone;
            float best_dist = 0.0f;
            for (int k = 0; k < 8; ++k) {
                const size_t j = donor(cur, k);
                if (j != kNone && (best == kNone || out.flow[j] > out.flow[best])) {
                    best = j;
                    best_dist = step_m(k);
                }
            }
            if (best == kNone) {
                break;
            }
            s += best_dist;
            cur = best;
        }
        const float slope = s > 0.0f
            ? std::max((bed0[cur] - bed0[mouth]) / s, kMinReachSlope)
            : kMinReachSlope;
        const float length = std::clamp(bankfull_depth(mouth) / slope,
                                        kMinBackwaterM, kMaxBackwaterM);
        stack.assign(1, {mouth, 0.0f});
        while (!stack.empty()) {
            const auto [c, sc] = stack.back();
            stack.pop_back();
            const float taper = 1.0f - glm::smoothstep(0.0f, 1.0f, sc / length);
            const float reachable =
                std::min(level[c], carve_floor(c) + kBackwaterMinSheetM);
            level[c] = std::max({sea_level, level[c] - hang * taper, reachable});
            for (int k = 0; k < 8; ++k) {
                const size_t j = donor(c, k);
                if (j != kNone && level[j] != inf && sc + step_m(k) < length) {
                    stack.emplace_back(j, sc + step_m(k));
                }
            }
        }
    }
}

// Desplome de las orillas del río en equilibrio. El tallado del cauce deja
// un corte vertical donde acaba (y en planta, el diente de la rejilla macro
// de la que viene la orilla): donde una celda supera el talud de reposo sobre
// una vecina, parte del exceso baja a ella (conserva volumen), como en un
// desplome de ribera. Solo a kBankCollapseCells de la lámina del río.
void collapse_banks(Heightfield& hf, const std::vector<float>& water_level,
                    const std::vector<std::uint8_t>& lake) {
    const int res = hf.resolution();
    const float cell = hf.cell_size();
    std::vector<float>& h = hf.data();
    const auto inner = [res](int x, int z) {
        return x >= 1 && z >= 1 && x < res - 1 && z < res - 1;
    };
    std::vector<int> dist(h.size(), -1);
    std::vector<size_t> active;
    for (size_t i = 0; i < h.size(); ++i) {
        if (!std::isnan(water_level[i]) && !lake[i]) {
            dist[i] = 0;
            active.push_back(i);
        }
    }
    for (size_t head = 0; head < active.size(); ++head) {
        const size_t i = active[head];
        if (dist[i] >= kBankCollapseCells) {
            continue;
        }
        const int x = static_cast<int>(i % static_cast<size_t>(res));
        const int z = static_cast<int>(i / static_cast<size_t>(res));
        for (int n = 0; n < 8; ++n) {
            const int nx = x + kDx[n];
            const int nz = z + kDz[n];
            if (!inner(nx, nz)) {
                continue;
            }
            const size_t ni = static_cast<size_t>(nz) * static_cast<size_t>(res)
                            + static_cast<size_t>(nx);
            if (dist[ni] < 0) {
                dist[ni] = dist[i] + 1;
                active.push_back(ni);
            }
        }
    }
    std::vector<float> delta(h.size(), 0.0f);
    for (int it = 0; it < kBankCollapseIterations; ++it) {
        bool moved = false;
        for (const size_t i : active) {
            const int x = static_cast<int>(i % static_cast<size_t>(res));
            const int z = static_cast<int>(i / static_cast<size_t>(res));
            if (!inner(x, z)) {
                continue;
            }
            float worst = 0.0f;
            size_t to = i;
            for (int n = 0; n < 8; ++n) {
                const size_t j = static_cast<size_t>(z + kDz[n]) * static_cast<size_t>(res)
                               + static_cast<size_t>(x + kDx[n]);
                if (dist[j] < 0) {
                    continue;
                }
                const float reach = cell * (kDx[n] != 0 && kDz[n] != 0 ? 1.4142f : 1.0f);
                const float excess = h[i] - h[j] - kBankReposeTan * reach;
                if (excess > worst) {
                    worst = excess;
                    to = j;
                }
            }
            if (to != i) {
                delta[i] -= 0.25f * worst;
                delta[to] += 0.25f * worst;
                moved = true;
            }
        }
        if (!moved) {
            break;
        }
        for (const size_t i : active) {
            h[i] += delta[i];
            delta[i] = 0.0f;
        }
    }
}

// Lagos de la llanura aluvial a la cota del freático. El aluvión es
// permeable y el nivel de un meandro abandonado sigue al del río vecino: el
// relleno de depresiones lo dejaba lleno hasta el vertedero, metros por
// encima del cauce que tiene al lado. Cada lago baja a la lámina del río más
// cercano (más kLakePerchM, lo que sostiene la lluvia); lo que queda en seco
// deja de ser lago (cicatriz de meandro con suelo) y las charcas residuales
// de menos de kMinTableLakeCells se purgan.
void settle_lakes_on_water_table(const Heightfield& hf, Hydrology& out) {
    const int res = hf.resolution();
    const std::vector<float>& h = hf.data();
    const auto inside = [res](int x, int z) { return x >= 0 && z >= 0 && x < res && z < res; };
    const auto at = [res](int x, int z) {
        return static_cast<size_t>(z) * static_cast<size_t>(res) + static_cast<size_t>(x);
    };
    // Lámina del río más cercano por frente de onda desde el agua del río.
    std::vector<float> table(h.size(), std::numeric_limits<float>::quiet_NaN());
    std::vector<size_t> queue;
    for (size_t i = 0; i < h.size(); ++i) {
        if (!std::isnan(out.water_level[i]) && !out.lake[i]) {
            table[i] = out.water_level[i];
            queue.push_back(i);
        }
    }
    if (queue.empty()) {
        return;
    }
    for (size_t head = 0; head < queue.size(); ++head) {
        const size_t i = queue[head];
        const int x = static_cast<int>(i % static_cast<size_t>(res));
        const int z = static_cast<int>(i / static_cast<size_t>(res));
        for (int n = 0; n < 8; ++n) {
            const int nx = x + kDx[n];
            const int nz = z + kDz[n];
            if (inside(nx, nz) && std::isnan(table[at(nx, nz)])) {
                table[at(nx, nz)] = table[i];
                queue.push_back(at(nx, nz));
            }
        }
    }
    // Componentes de lago (8-conexas) con un predicado de pertenencia.
    std::vector<std::uint8_t> seen(h.size(), 0);
    std::vector<size_t> component;
    const auto collect = [&](size_t start) {
        component.assign(1, start);
        seen[start] = 1;
        for (size_t head = 0; head < component.size(); ++head) {
            const size_t i = component[head];
            const int x = static_cast<int>(i % static_cast<size_t>(res));
            const int z = static_cast<int>(i / static_cast<size_t>(res));
            for (int n = 0; n < 8; ++n) {
                const int nx = x + kDx[n];
                const int nz = z + kDz[n];
                if (inside(nx, nz) && !seen[at(nx, nz)] && out.lake[at(nx, nz)]) {
                    seen[at(nx, nz)] = 1;
                    component.push_back(at(nx, nz));
                }
            }
        }
    };
    const auto drain = [&](size_t i) {
        out.lake[i] = 0;
        out.water_level[i] = kNoWater;
    };
    for (size_t start = 0; start < h.size(); ++start) {
        if (!out.lake[start] || seen[start]) {
            continue;
        }
        collect(start);
        float level = out.water_level[start];
        for (const size_t i : component) {
            level = std::min(level, table[i] + kLakePerchM);
        }
        for (const size_t i : component) {
            if (h[i] >= level - 0.05f) {
                drain(i);
            } else {
                out.water_level[i] = level;
            }
        }
    }
    std::fill(seen.begin(), seen.end(), std::uint8_t{0});
    for (size_t start = 0; start < h.size(); ++start) {
        if (!out.lake[start] || seen[start]) {
            continue;
        }
        collect(start);
        if (static_cast<int>(component.size()) < kMinTableLakeCells) {
            for (const size_t i : component) {
                drain(i);
            }
        }
    }
}

// Caudal de una receptora al recibir a su donante. El aporte exterior de un río
// alóctono (~5e8 celdas) agota la mantisa del float: sumar una celda no lo
// cambia, las celdas seguidas del cauce empatan y quien busca la receptora por
// «más caudal que la propia» encuentra el eje cortado. Se garantiza el
// siguiente float: el error queda por debajo del 0.03 % en todo el recorrido, y
// con caudales menores de 2^24 celdas la suma es exacta y nada cambia.
float accumulated_flow(float receiver, float donor) {
    return std::max(receiver + donor,
                    std::nextafter(donor, std::numeric_limits<float>::max()));
}

// Devuelve al río toda componente de lago que atraviese el troncal: una poza
// del cauce por la que pasa el río grande no es un lago (no lo represa: lo
// atraviesa), y su lámina es la del río, no la del vertedero de la poza.
void return_trunk_lakes_to_river(Hydrology& out, int res) {
    const float trunk_flow =
        kTrunkFlowFrac * *std::max_element(out.flow.begin(), out.flow.end());
    std::vector<size_t> stack;
    const auto release = [&](size_t i) {
        out.lake[i] = 0;
        out.water_level[i] = kNoWater;
        stack.push_back(i);
    };
    for (size_t start = 0; start < out.lake.size(); ++start) {
        if (!out.lake[start] || out.flow[start] < trunk_flow) {
            continue;
        }
        release(start);
        while (!stack.empty()) {
            const size_t i = stack.back();
            stack.pop_back();
            const int x = static_cast<int>(i % static_cast<size_t>(res));
            const int z = static_cast<int>(i / static_cast<size_t>(res));
            for (int n = 0; n < 8; ++n) {
                const int nx = x + kDx[n];
                const int nz = z + kDz[n];
                if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                    continue;
                }
                const size_t ni = static_cast<size_t>(nz) * static_cast<size_t>(res)
                                + static_cast<size_t>(nx);
                if (out.lake[ni]) {
                    release(ni);
                }
            }
        }
    }
}

// Cadena D8 del río troncal, de la entrada a la salida.
std::vector<size_t> trunk_chain(const std::vector<float>& flow, const std::vector<size_t>& order,
                                const std::vector<size_t>& downstream) {
    constexpr size_t kNone = std::numeric_limits<size_t>::max();
    const float trunk_flow = kTrunkFlowFrac * *std::max_element(flow.begin(), flow.end());
    // `order` va de cumbre a mar: la primera celda troncal es la entrada.
    const auto head = std::find_if(order.begin(), order.end(),
                                   [&](size_t i) { return flow[i] >= trunk_flow; });
    std::vector<size_t> chain;
    for (size_t i = head == order.end() ? kNone : *head; i != kNone; i = downstream[i]) {
        chain.push_back(i);
    }
    return chain;
}

// Distancia recorrida (m) desde la entrada hasta cada celda de la cadena.
std::vector<float> chain_distance(const std::vector<size_t>& chain, int res, float cell) {
    const auto side = static_cast<size_t>(res);
    std::vector<float> along(chain.size(), 0.0f);
    for (size_t k = 1; k < chain.size(); ++k) {
        const size_t a = chain[k - 1];
        const size_t b = chain[k];
        const bool diagonal = a % side != b % side && a / side != b / side;
        along[k] = along[k - 1] + cell * (diagonal ? 1.4142f : 1.0f);
    }
    return along;
}

// Reparte aguas arriba los saltos del lecho del troncal (el retroceso de un
// umbral que el río ya ha cortado). Un salto de 2 m en una celda deja en la
// lámina de un río de 90 m un escalón con la forma del disco de tallado. Solo
// talla: la pendiente del eje queda acotada por kTrunkMaxSlope.
void ramp_trunk_bed(Heightfield& hf, const std::vector<size_t>& chain) {
    const std::vector<float> along = chain_distance(chain, hf.resolution(), hf.cell_size());
    for (size_t k = chain.size(); k-- > 1;) {
        const float top =
            hf.data()[chain[k]] + kTrunkMaxSlope * (along[k] - along[k - 1]);
        hf.data()[chain[k - 1]] = std::min(hf.data()[chain[k - 1]], top);
    }
}

// Anchura de cauce lleno del troncal con la pendiente de un tramo largo
// centrado en la celda. Con la de 20 m, cada rellano del lecho abría el cauce
// al doble de su ancho y el río era un rosario de pozas circulares.
void smooth_trunk_width(std::vector<float>& channel_w, const std::vector<size_t>& chain,
                        const std::vector<float>& bed, const std::vector<float>& flow, int res,
                        float cell) {
    const auto n = static_cast<std::ptrdiff_t>(chain.size());
    const auto half = std::min(static_cast<std::ptrdiff_t>(kTrunkSlopeReachM * 0.5f / cell),
                               (n - 1) / 2);
    if (half < 1) {
        return;
    }
    const std::vector<float> along = chain_distance(chain, res, cell);
    for (std::ptrdiff_t k = 0; k < n; ++k) {
        const std::ptrdiff_t mid = std::clamp(k, half, n - 1 - half);
        const auto up = static_cast<size_t>(mid - half);
        const auto down = static_cast<size_t>(mid + half);
        const float slope = std::max(0.0f, bed[chain[up]] - bed[chain[down]])
                          / (along[down] - along[up]);
        const size_t i = chain[static_cast<size_t>(k)];
        channel_w[i] = hydraulics::bankfull_width_m(
            hydraulics::bankfull_discharge_m3s(flow[i] * cell * cell), slope);
    }
}

} // namespace

Hydrology compute_hydrology(Heightfield& hf, const TerrainConfig& cfg,
                            const Noise& noise,
                            const CropBoundary& boundary) {
    const int res = hf.resolution();
    const auto idx = [res](int x, int z) {
        return static_cast<size_t>(z) * static_cast<size_t>(res) + static_cast<size_t>(x);
    };
    constexpr size_t kNone = std::numeric_limits<size_t>::max();

    // Sinuosidad: ondulación suave (±0.8 m, λ≈220 m) SOLO en llanuras, antes
    // del relleno — el D8 sobre la superficie ondulada serpentea de forma
    // natural en vez de trazar cauces rectos.
    // Nota (auditoría 2026-07-09): el comentario decía ±1.2 m/λ430 m — tuning
    // viejo, reconciliado con el código real. La perturbación se suma a la
    // llanura ENTERA (no solo al cauce): serpenteo cosmético, no dinámica de
    // meandros (A2 descartado por diseño). Se acepta así, documentado.
    // Con ríos aluviales en equilibrio el cauce y su microrrelieve (barras,
    // diques, surcos) los trae simulados el motor del mundo: la ondulación
    // los taparía y llenaría de pozas el lecho.
    const bool graded = recipe_for(cfg.world).graded_rivers;
    // Río alóctono encajonado en roca: llega con el caudal de una cuenca
    // exterior y cruza el recorte por el fondo de su cañón.
    const bool incised_trunk = recipe_for(cfg.world).exterior_inflow && !graded;
    if (!graded) {
        std::vector<float> flatness(hf.data().size(), 0.0f);
        const float inv_cell = 1.0f / hf.cell_size();
        for (int z = 1; z < res - 1; ++z) {
            for (int x = 1; x < res - 1; ++x) {
                const float sx = std::abs(hf.at(x + 1, z) - hf.at(x - 1, z));
                const float sz = std::abs(hf.at(x, z + 1) - hf.at(x, z - 1));
                const float slope = std::max(sx, sz) * 0.5f * inv_cell;
                flatness[idx(x, z)] =
                    1.0f - glm::clamp(slope / 0.04f, 0.0f, 1.0f);
            }
        }
        for (int z = 1; z < res - 1; ++z) {
            for (int x = 1; x < res - 1; ++x) {
                const size_t i = idx(x, z);
                if (flatness[i] <= 0.0f) {
                    continue;
                }
                const glm::vec3 p_km{hf.world_x(x) / 1000.0f, 0.0f,
                                     hf.world_z(z) / 1000.0f};
                hf.data()[i] += noise.fbm(p_km * 4.5f + glm::vec3{5.9f, 0.0f, -71.2f}, 2)
                              * 0.8f * flatness[i];
            }
        }
    }

    std::vector<float> filled = fill_depressions(hf, boundary);

    // Orden de proceso: de mayor a menor altura rellenada (el flujo baja).
    std::vector<size_t> order(filled.size());
    for (size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::sort(order.begin(), order.end(),
              [&filled](size_t a, size_t b) { return filled[a] > filled[b]; });

    Hydrology out;
    out.flow.assign(filled.size(), 1.0f);
    if (boundary.inflow_cells.size() == out.flow.size()) {
        for (size_t i = 0; i < out.flow.size(); ++i) {
            out.flow[i] += boundary.inflow_cells[i];
        }
    }
    out.water_level.assign(filled.size(), kNoWater);
    out.lake.assign(filled.size(), 0);

    // Flujo D8 con desempate estocástico: cuando dos vecinos bajan casi lo
    // mismo, un hash por celda decide — los cauces serpentean localmente en
    // vez de trazar rectas paralelas siguiendo el gradiente dominante.
    const auto cell_hash = [](int x, int z) {
        std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u
                        + static_cast<std::uint32_t>(z) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>(h & 0xFFFFu) / 65535.0f;
    };

    std::vector<size_t> downstream(filled.size(), kNone);
    for (const size_t i : order) {
        const int x = static_cast<int>(i % static_cast<size_t>(res));
        const int z = static_cast<int>(i / static_cast<size_t>(res));

        float best_drop = 0.0f;
        float second_drop = 0.0f;
        size_t best = kNone;
        size_t second = kNone;
        for (int n = 0; n < 8; ++n) {
            const int nx = x + kDx[n];
            const int nz = z + kDz[n];
            if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                continue;
            }
            const float drop = filled[i] - filled[idx(nx, nz)];
            if (drop > best_drop) {
                second_drop = best_drop;
                second = best;
                best_drop = drop;
                best = idx(nx, nz);
            } else if (drop > second_drop) {
                second_drop = drop;
                second = idx(nx, nz);
            }
        }
        if (second != kNone && second_drop > 0.55f * best_drop
            && cell_hash(x, z) < 0.5f) {
            best = second;
        }
        downstream[i] = best;
        if (best != kNone) {
            out.flow[best] = incised_trunk ? accumulated_flow(out.flow[best], out.flow[i])
                                           : out.flow[best] + out.flow[i];
        }
    }


    // ---- Ríos ----
    // El umbral se normaliza: expresado en celdas de un mapa 1024, escala con
    // el área real para que el slider signifique lo mismo a cualquier resolución.
    const float threshold = cfg.river_flow_threshold
                          * (static_cast<float>(res) * static_cast<float>(res))
                          / (1024.0f * 1024.0f);

    // 1) Incisión fluvial (stream power law, esquema implícito de Braun &
    //    Willett 2013): cada celda se erosiona hacia su receptora con fuerza
    //    F ∝ √(caudal). Procesando de mar a cumbre (orden ascendente) el
    //    esquema es O(n) e incondicionalmente estable. Resultado: perfiles
    //    longitudinales cóncavos (sin caídas verticales), valles en V y
    //    cañones donde coinciden caudal y pendiente.
    for (int it = 0; it < cfg.fluvial_iterations; ++it) {
        for (auto rit = order.rbegin(); rit != order.rend(); ++rit) {
            const size_t i = *rit;
            const size_t down = downstream[i];
            if (down == kNone) {
                continue;
            }
            float& h = hf.data()[i];
            const float h_down = hf.data()[down];
            if (h <= h_down || h <= cfg.sea_level - 2.0f) {
                continue; // solo talla, nunca eleva
            }
            // Suelo relativo: el lecho queda siempre por encima del lecho
            // aguas abajo — sin tajos excavados hasta la cota del mar.
            const float min_bed = cfg.sea_level + 1.5f
                                + (h_down - cfg.sea_level) * 0.08f;
            if (h <= min_bed) {
                continue;
            }
            // Stream power completo K·A^m·S^n (m=0.5, n=0.7, Whipple &
            // Tucker): la pendiente manda — gargantas y cañones en montaña,
            // incisión casi nula en llanura.
            const int xi = static_cast<int>(i % static_cast<size_t>(res));
            const int zi = static_cast<int>(i / static_cast<size_t>(res));
            const int xd = static_cast<int>(down % static_cast<size_t>(res));
            const int zd = static_cast<int>(down / static_cast<size_t>(res));
            const float dist = hf.cell_size()
                             * ((xi != xd && zi != zd) ? 1.4142f : 1.0f);
            const float slope = (h - h_down) / dist;
            const float f = std::min(
                cfg.fluvial_strength * std::sqrt(out.flow[i] / threshold)
                    * std::pow(slope + 1e-4f, 0.7f),
                1.6f);
            h = std::max((h + f * h_down) / (1.0f + f), min_bed);
        }
    }

    // Cota máxima del relieve (para clasificar los lagos de montaña naturales
    // en el log de diagnóstico). GLACIACIÓN ELIMINADA 2026-07-10: la
    // sobreexcavación glaciar daba lagos-pozo (>100 m) y su tope estaba acoplado
    // al drenaje (bajarlo disparaba el agua perchada ×6); los lagos de altura
    // ahora emergen solo del relieve + priority-flood.
    const float terrain_max =
        *std::max_element(hf.data().begin(), hf.data().end());
    // La incisión fluvial ha cambiado el terreno desde el primer relleno:
    // recalcular SIEMPRE antes de detectar lagos. Con el relleno viejo, cada
    // cauce tallado quedaba por debajo de él y salía una tira de "lago"
    // fantasma a lo largo de todos los ríos.
    filled = fill_depressions(hf, boundary);

    // Lagos: donde el relleno superó el suelo original (si el suelo del mundo
    // retiene el agua: el volcánico joven la infiltra).
    const bool lakes = recipe_for(cfg.world).surface_lakes;
    for (size_t i = 0; i < filled.size(); ++i) {
        if (lakes && filled[i] > hf.data()[i] + kLakeEpsilon && filled[i] > cfg.sea_level) {
            out.water_level[i] = filled[i];
        }
    }

    // Purga de microlagos: la erosión deja miles de charcos de 1-3 celdas que
    // ensucian el mapa. Se eliminan las componentes conexas pequeñas o someras.
    //
    // Breach de depresiones someras (decisión Rodrigo 2026-07-10, "río naciendo
    // en la cresta"): una depresión somera NO se embalsa — el agua desbordante
    // rompe el sillín y se talla su desagüe (breaching, Lindsay 2016). Solo
    // queda como lago la cubeta honda de verdad. El intento de breach camina
    // aguas abajo desde el fondo de la depresión (el D8 sobre el relleno sale
    // por el sillín) tallando una rampa descendente; si no alcanza terreno que
    // drene en pocas celdas (sillín gordo — p. ej. una llanura), se desiste y
    // el lago se queda: el agua solo corta sillines finos. Física, no cota.
    {
        constexpr int kMinLakeCells = 60;
        constexpr float kMinLakeDepth = 1.2f;
        // Umbral de breach: por debajo de esta profundidad la lámina no tiene
        // volumen que justifique cubeta — el desborde la vacía.
        constexpr float kBreachMaxDepth = 4.0f;
        constexpr int kBreachMaxCarve = 120;   // sillín máximo talladle (~300 m)
        constexpr float kBreachStep = 0.05f;   // caída de la rampa por celda (m)
        int mountain_lakes_logged = 0;
        int breached_logged = 0;

        // Talla una rampa monótona descendente desde el fondo de la depresión
        // siguiendo el D8 del relleno. Devuelve true si alcanzó terreno que ya
        // drena (éxito: aplica el tallado); false si el sillín es demasiado
        // largo (no toca el terreno).
        const auto try_breach = [&](size_t pit) {
            std::vector<std::pair<size_t, float>> carve;
            float level = hf.data()[pit];
            size_t i = downstream[pit];
            for (int steps = 0; steps < kBreachMaxCarve && i != kNone; ++steps) {
                level -= kBreachStep;
                if (hf.data()[i] <= level) {
                    for (const auto& [ci, ch] : carve) {
                        hf.data()[ci] = ch;
                    }
                    return true; // el desagüe ya drena
                }
                carve.emplace_back(i, level);
                i = downstream[i];
            }
            return false;
        };

        std::vector<bool> visited(filled.size(), false);
        std::vector<size_t> component;
        std::vector<size_t> stack;

        for (size_t start = 0; start < filled.size(); ++start) {
            if (visited[start] || std::isnan(out.water_level[start])) {
                continue;
            }
            component.clear();
            stack.assign(1, start);
            visited[start] = true;
            float max_depth = 0.0f;
            size_t pit = start; // celda más honda: arranque del breach

            while (!stack.empty()) {
                const size_t i = stack.back();
                stack.pop_back();
                component.push_back(i);
                const float depth = out.water_level[i] - hf.data()[i];
                if (depth > max_depth) {
                    max_depth = depth;
                    pit = i;
                }

                const int x = static_cast<int>(i % static_cast<size_t>(res));
                const int z = static_cast<int>(i / static_cast<size_t>(res));
                for (int n = 0; n < 8; ++n) {
                    const int nx = x + kDx[n];
                    const int nz = z + kDz[n];
                    if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                        continue;
                    }
                    const size_t ni = idx(nx, nz);
                    if (!visited[ni] && !std::isnan(out.water_level[ni])) {
                        visited[ni] = true;
                        stack.push_back(ni);
                    }
                }
            }

            if (static_cast<int>(component.size()) < kMinLakeCells
                || max_depth < kMinLakeDepth) {
                for (const size_t i : component) {
                    out.water_level[i] = kNoWater;
                }
            } else if (max_depth < kBreachMaxDepth && try_breach(pit)) {
                // Depresión somera con sillín fino: el agua lo rompe y drena.
                // Sin lago no hay efluente "nacido río hecho" — se acabaron
                // los ríos manando de una cresta.
                for (const size_t i : component) {
                    out.water_level[i] = kNoWater;
                }
                if (breached_logged < 8) {
                    const int bx = static_cast<int>(pit % static_cast<size_t>(res));
                    const int bz = static_cast<int>(pit / static_cast<size_t>(res));
                    std::cout << "  breach de charco @ ("
                              << static_cast<int>(hf.world_x(bx)) << ", "
                              << static_cast<int>(hf.world_z(bz)) << ") prof "
                              << max_depth << " m ("
                              << component.size() << " celdas)\n";
                    ++breached_logged;
                }
            } else {
                for (const size_t i : component) {
                    out.lake[i] = 1;
                }
                // Verificable sin volar a ciegas: los lagos de montaña son
                // emergentes y encontrarlos a mano cuesta más que generarlos.
                if (out.water_level[start] > 0.28f * terrain_max
                    && mountain_lakes_logged < 8) {
                    const int lx = static_cast<int>(start % static_cast<size_t>(res));
                    const int lz = static_cast<int>(start / static_cast<size_t>(res));
                    std::cout << "  lago de montana @ ("
                              << static_cast<int>(hf.world_x(lx)) << ", "
                              << static_cast<int>(hf.world_z(lz)) << ") cota "
                              << static_cast<int>(out.water_level[start])
                              << " m prof " << static_cast<int>(max_depth)
                              << " m (" << component.size() << " celdas)\n";
                    ++mountain_lakes_logged;
                }
            }
        }
    }

    // Río grande que cruza el recorte: sus pozas son río. En el cañón, además,
    // la lámina del lago quedaba metros por encima de la del río de al lado, con
    // un muro de agua a lo largo del eje; la monotonía del lecho corta después
    // los umbrales que las cerraban.
    if (graded || incised_trunk) {
        return_trunk_lakes_to_river(out, res);
    }

    // ---- Agua v2: efluentes de lagos + perfil monótono ----
    // Cada lago desagua por su saddle con caudal heredado (el efluente nace
    // río hecho, no arroyo); después se eliminan las contrapendientes del
    // lecho para que ningún cauce quede embalsado por bultos residuales.
    out.whitewater.assign(filled.size(), 0);
    std::vector<std::uint8_t> from_lake(filled.size(), 0);
    // En la llanura aluvial los lagos (meandros abandonados) no desaguan por
    // un cauce tallado: rebosan en crecida y el resto del año filtran.
    if (!graded) {
        connect_lake_effluents(hf, out, downstream, threshold, cfg.sea_level,
                               from_lake);
    }
    // Caudal desde el que una celda es del río alóctono (sin él, ninguna).
    const float trunk_flow = incised_trunk
        ? kTrunkFlowFrac * *std::max_element(out.flow.begin(), out.flow.end())
        : std::numeric_limits<float>::infinity();
    // Río aluvial en equilibrio (llanura de pendiente ~1e-4): su lecho ya es
    // el perfil de equilibrio y sus pozas son remansos, no bultos que cortar.
    // Tallar la monotonía hundiría todo el cauce aguas abajo hasta la cota de
    // la poza más honda, porque esa pendiente no recupera un metro en 10 km.
    if (!graded) {
        enforce_monotone_beds(hf, out, order, downstream, threshold, cfg.sea_level, trunk_flow);
    }
    const std::vector<size_t> trunk = incised_trunk
        ? trunk_chain(out.flow, order, downstream) : std::vector<size_t>{};
    ramp_trunk_bed(hf, trunk);

    const std::vector<float> bed0(hf.data()); // lecho tras la incisión

    const auto is_river = [&](size_t i) {
        return out.flow[i] >= threshold && bed0[i] > cfg.sea_level;
    };

    // 2) Nivel de agua sobre el LECHO final (no sobre el terreno sin tallar:
    //    eso dejaba el agua flotando). Profundidad según caudal, y monótono
    //    decreciente aguas abajo.
    std::vector<float> level(filled.size(), std::numeric_limits<float>::infinity());
    // Geometría hidráulica ABSOLUTA (hallazgo #4 de la auditoría 2026-10):
    // cada tramo toma la anchura y el calado de cauce lleno de SU caudal en
    // m³/s (hydraulic_geometry.h: Leopold-Maddock con coeficientes de
    // Hey-Thorne y techo de Finnegan en pendiente), no una fracción del río
    // mayor del mapa. `flow` es área drenada en celdas.
    const float cell = hf.cell_size();
    const float cell_area = cell * cell;
    const auto bankfull_q = [&](size_t i) {
        return hydraulics::bankfull_discharge_m3s(out.flow[i] * cell_area);
    };
    // Pendiente del tramo: caída del lecho a lo largo de ~20 m de traza D8
    // aguas abajo (la de una sola celda es el escalón de la monotonía).
    constexpr int kSlopeReachCells = 8;
    constexpr int kGradedReachCells = 200;
    const auto reach_slope = [&](size_t i) {
        size_t j = i;
        float run = 0.0f;
        const int reach_cells = graded ? kGradedReachCells : kSlopeReachCells;
        for (int k = 0; k < reach_cells && downstream[j] != kNone; ++k) {
            const size_t d = downstream[j];
            const bool diagonal = (d % static_cast<size_t>(res)
                                   != j % static_cast<size_t>(res))
                               && (d / static_cast<size_t>(res)
                                   != j / static_cast<size_t>(res));
            run += cell * (diagonal ? 1.4142f : 1.0f);
            j = d;
        }
        if (run <= 0.0f) {
            return 0.0f;
        }
        // Río en equilibrio: pendiente de la lámina de remanso en un tramo
        // largo (la del lecho celda a celda es rizado de milímetros).
        const float drop = graded ? filled[i] - filled[j] : bed0[i] - bed0[j];
        return std::max(0.0f, drop / run);
    };
    // Anchura de cauce lleno (m) de toda celda con caudal de río; la usan
    // también los pases de riverscape (confluencias, cascadas, deltas, barras).
    std::vector<float> channel_w(filled.size(), 0.0f);
    for (size_t i = 0; i < channel_w.size(); ++i) {
        if (out.flow[i] >= threshold) {
            channel_w[i] =
                hydraulics::bankfull_width_m(bankfull_q(i), reach_slope(i));
        }
    }

    if (incised_trunk) {
        smooth_trunk_width(channel_w, trunk, bed0, out.flow, res, cell);
    }

    // Los ríos nacen gradualmente: cauce y lámina crecen desde cero durante
    // el primer tramo (rampa hasta 3× el umbral — física: duplicar el área
    // de drenaje mínima). EXCEPCIÓN: el efluente de un lago nace río hecho —
    // hereda el caudal de toda la cuenca embalsada.
    const auto birth_of = [&](size_t i) {
        if (from_lake[i]) {
            return 1.0f;
        }
        return glm::clamp((out.flow[i] / threshold - 1.0f) / 2.0f, 0.0f, 1.0f);
    };
    // FRANCOBORDO (feedback 2026-07-13 "agua en un plato llano"): la lámina
    // nace ENCAJADA bajo el terreno original — el río va DENTRO de su cauce y
    // la orilla natural queda por encima del agua. Antes la lámina se asentaba
    // bed0 + calado (sobre el terreno) y el único recipiente era el socavón
    // cosmético de 0.35 m: en llanura el agua quedaba posada en el llano, con
    // paredes de agua en el borde de la cinta. El CALADO no se pierde: el
    // tallado del paso 3 excava el lecho por debajo de la lámina como siempre.
    constexpr float kFreeboard = 0.45f;
    // En el río en equilibrio la lámina es la de aguas medias: el calado
    // normal de Manning del caudal medio sobre el relleno de depresiones del
    // lecho (monótono aguas abajo por construcción). El cauce lo trae hecho el
    // motor del mundo y el agua lo ocupa hasta esa cota.
    const auto settled_level = [&](size_t i) {
        if (!graded) {
            return bed0[i] - kFreeboard;
        }
        const float q = hydraulics::mean_discharge_m3s(out.flow[i] * cell_area);
        return std::max(filled[i], bed0[i])
             + hydraulics::normal_depth_m(q, channel_w[i], reach_slope(i));
    };

    for (const size_t i : order) { // de arriba a abajo
        if (!is_river(i)) {
            continue;
        }
        if (level[i] == std::numeric_limits<float>::infinity()) {
            level[i] = settled_level(i);
        }
        // Los lagos imponen su lámina (el efluente nace en el vertedero y se
        // encaja aguas abajo por la regla de mínimo).
        if (!std::isnan(out.water_level[i])) {
            level[i] = out.water_level[i];
        }
        const size_t down = downstream[i];
        if (down != kNone && is_river(down)) {
            const float own_down = settled_level(down);
            const float candidate = std::min(level[i], own_down);
            if (level[down] == std::numeric_limits<float>::infinity()
                || candidate < level[down]) {
                level[down] = candidate;
            }
        }
    }

    // 2b) Remanso en las desembocaduras: la lámina del tramo final enrasa con
    //     el mar. El calado de cauce lleno es el mismo thalweg 1.5·d de la
    //     geometría hidráulica con que se talla el cauce en el paso 3, y el
    //     suelo de tallado es el mismo de ese paso (garganta máxima).
    const auto axis_depth_of = [&](size_t i) {
        return std::max(1.5f * hydraulics::regime_depth_m(bankfull_q(i)), 0.5f)
             * birth_of(i);
    };
    //     Sin océano no hay remanso: el río sale por el borde del dominio
    //     con su flujo normal (su nivel de base está fuera del recorte).
    if (recipe_for(cfg.world).has_ocean) {
        apply_backwater(level, hf, bed0, out, downstream, cfg.sea_level, is_river,
                        axis_depth_of, [&](size_t i) {
                            return settled_level(i) - axis_depth_of(i) - kMaxGorgeCutM;
                        });
    }

    // Río en equilibrio: celdas que la lámina de cada celda pintada puede
    // inundar a su alrededor (una anchura de cauce lleno de su tramo).
    std::vector<float> flood_reach(graded ? filled.size() : 0, 0.0f);

    // Río alóctono: cota de la lámina del eje en cada celda de su sección
    // (−inf fuera de ella).
    std::vector<float> section_level(incised_trunk ? filled.size() : 0,
                                     -std::numeric_limits<float>::infinity());

    // 3) Anchura del cauce y llanura aluvial respecto al lecho de la incisión.
    for (int z = 1; z < res - 1; ++z) {
        for (int x = 1; x < res - 1; ++x) {
            const size_t i = idx(x, z);
            if (!is_river(i) || level[i] == std::numeric_limits<float>::infinity()) {
                continue;
            }
            // Dentro de un lago no se talla cauce ni se pinta lámina de río:
            // el lago ya tiene su superficie de equilibrio (vertedero). Sin
            // esto, el cauce interior pintaba la superficie del lago en un
            // radio que desbordaba la orilla → agua flotando en la ladera
            // de salida. El desagüe arranca desde el lecho de la presa con
            // el grosor normal del río.
            if (out.lake[i]) {
                continue;
            }
            // El nacimiento escala TODO el cauce (profundidad y anchura), no
            // solo la lámina: sin esto el canal tallado aparecía de golpe.
            const float birth = birth_of(i);
            if (birth < 0.05f) {
                continue; // aún no hay cauce visible
            }
            // Sección parabólica de cauce lleno: semiancho w/2 en celdas (con
            // suelo de una celda: la rejilla de 2.4 m no resuelve cauces más
            // finos) y calado de thalweg 1.5·d (en una parábola el calado
            // medio es 2/3 del máximo), con el mínimo visible de siempre.
            const float half_w =
                std::max(1.0f, 0.5f * channel_w[i] / cell * birth);
            const float axis_depth = axis_depth_of(i);
            const int radius = static_cast<int>(std::ceil(half_w));
            const float surface = level[i];
            // El cauce corta su salida en los vertederos, pero SOLO hasta
            // ~6 m de garganta: sin límite, excavaba zanjas de decenas de
            // metros de paredes verticales atravesando laderas. Si el
            // vertedero es más alto, lo que hay ahí es un lago, no un tajo.
            const float bed_target = settled_level(i) - axis_depth;
            const float axis_bed =
                std::max(std::min(bed_target, surface - 0.5f * birth),
                         bed_target - kMaxGorgeCutM);

            // Sin llanura aluvial estampada: el fondo de valle llano lo
            // construye la sedimentación del LEM (Yuan 2019), que deposita
            // donde cae la capacidad de transporte. Aquí solo se talla la
            // sección del cauce.
            for (int dz = -radius - 1; dz <= radius + 1; ++dz) {
                for (int dx = -radius - 1; dx <= radius + 1; ++dx) {
                    const int nx = x + dx;
                    const int nz = z + dz;
                    if (nx < 1 || nz < 1 || nx >= res - 1 || nz >= res - 1) {
                        continue;
                    }
                    const float r = std::sqrt(static_cast<float>(dx * dx + dz * dz))
                                  / half_w;
                    const size_t ni = idx(nx, nz);
                    // El río en equilibrio ahonda su cauce, no lo ensancha:
                    // la orilla (barra, dique o terraza) la dejó el motor del
                    // mundo y el disco de tallado no la corta.
                    if (graded && bed0[ni] > surface + kGradedBankM) {
                        continue;
                    }

                    if (r <= 1.0f) {
                        // Lecho: hondo en el eje, sube hacia la orilla y llega
                        // al lecho original en r = 1 (anchura de cauce lleno).
                        const float bed =
                            axis_bed + (bed0[i] - axis_bed) * (r * r);
                        if (hf.data()[ni] > bed) {
                            hf.data()[ni] = bed;
                        }
                    }
                    // Lámina de agua justo por encima del lecho local. Regla
                    // de MÍNIMO: el agua se asienta en el nivel más bajo del
                    // canal cercano — con máximo, las celdas aguas arriba
                    // pintaban su nivel alto sobre las de abajo y el agua
                    // quedaba flotando en escalones.
                    // Puerta de ESTUARIO (N2): sobre terreno ahogado (lecho
                    // original bajo el mar) el agua es MAR, no lámina de río
                    // — sin ella, la cinta del último tramo pintaba lenguas
                    // de río flotando sobre las rías de la transgresión.
                    if (r <= 1.05f && !out.lake[ni] && birth > 0.1f
                        && bed0[ni] > cfg.sea_level) {
                        float candidate = surface;
                        if (level[ni] != std::numeric_limits<float>::infinity()) {
                            candidate = std::min(candidate, level[ni]);
                        }
                        if (hf.data()[ni] < candidate - 0.05f) {
                            if (graded) {
                                flood_reach[ni] = std::max(flood_reach[ni], channel_w[i] / cell);
                            }
                            out.water_level[ni] = std::isnan(out.water_level[ni])
                                ? candidate
                                : std::min(out.water_level[ni], candidate);
                            if (out.flow[i] >= trunk_flow) {
                                section_level[ni] = out.water_level[ni];
                            }
                            // Socavón garantizado: toda celda con lámina tiene
                            // cauce debajo — sin agua "pasando por encima".
                            hf.data()[ni] =
                                std::min(hf.data()[ni], candidate - 0.35f);
                        }
                    }
                }
            }
        }
    }

    // Río en equilibrio: la lámina de aguas medias ocupa lo que queda bajo
    // ella y conectado al cauce hasta una anchura de cauce lleno, no solo el
    // disco de tallado alrededor de la traza D8 (que en un lecho llano no va
    // por el centro). Sin esto la orilla del agua era el festón de los discos
    // y quedaba cauce seco por debajo de la lámina.
    if (graded) {
        collapse_banks(hf, out.water_level, out.lake);
        // Lo que el desplome ha levantado sobre la lámina deja de ser agua.
        for (size_t i = 0; i < out.water_level.size(); ++i) {
            if (!std::isnan(out.water_level[i]) && !out.lake[i]
                && hf.data()[i] >= out.water_level[i] - 0.05f) {
                out.water_level[i] = kNoWater;
                flood_reach[i] = 0.0f;
            }
        }
        std::queue<size_t> frontier;
        for (size_t i = 0; i < out.water_level.size(); ++i) {
            if (flood_reach[i] > 0.0f) {
                frontier.push(i);
            }
        }
        while (!frontier.empty()) {
            const size_t i = frontier.front();
            frontier.pop();
            if (flood_reach[i] < 1.0f) {
                continue;
            }
            const int x = static_cast<int>(i % static_cast<size_t>(res));
            const int z = static_cast<int>(i / static_cast<size_t>(res));
            for (int n = 0; n < 8; ++n) {
                const int nx = x + kDx[n];
                const int nz = z + kDz[n];
                if (nx < 1 || nz < 1 || nx >= res - 1 || nz >= res - 1) {
                    continue;
                }
                const size_t ni = idx(nx, nz);
                if (!std::isnan(out.water_level[ni]) || out.lake[ni]
                    || hf.data()[ni] >= out.water_level[i] - 0.05f) {
                    continue;
                }
                out.water_level[ni] = out.water_level[i];
                flood_reach[ni] = flood_reach[i] - 1.0f;
                frontier.push(ni);
            }
        }
    }

    if (graded) {
        settle_lakes_on_water_table(hf, out);
    }

    // ---- Agua v2: cascadas y rápidos ----
    // Sobre el perfil z(s) de cada río: los knickpoints se colapsan en
    // rellano + pared + plunge pool y los tramos de rápido reciben
    // micro-escalones + flag whitewater. Después del tallado: la zona
    // remodelada reasienta su propia lámina.
    if (!graded) {
        carve_cascades(hf, out, order, downstream, threshold, channel_w,
                       cfg.sea_level);
    }
    // El tallado y los micro-escalones pueden dejar contrapendientes de
    // decimales en las costuras (frontera de zona de rápidos, confluencias):
    // segunda pasada de monotonía, que solo talla.
    if (!graded) {
        enforce_monotone_beds(hf, out, order, downstream, threshold, cfg.sea_level, trunk_flow);
    }

    // ---- Agua v2: confluencias, deltas e islotes ----
    // Poza de socavación + espigón de grava en cada unión madura; lóbulos
    // deltaicos con distributarios en las bocas grandes de costa tendida;
    // barras fluviales emergentes en los tramos anchos y tendidos.
    const RiverscapeParams rsp{threshold, channel_w, cfg.sea_level, cfg.seed, trunk_flow};
    smooth_confluences(hf, out, order, downstream, rsp);
    build_deltas(hf, out, order, downstream, rsp);
    stamp_channel_bars(hf, out, order, downstream, rsp);

    // 4) Tensión de superficie: la lámina no cae a MUROS verticales. En los
    // vertederos de lago y knickpoints NO declarados el nivel caía varios
    // metros en una celda y el agua se dibujaba como una pared azul cruzando
    // el río. Donde el nivel cae más de ~40° hacia la receptora, se reparte
    // en una rampa de cascada a lo largo del flujo (procesando de cumbre a
    // mar, las rampas largas se encadenan solas). Las CASCADAS declaradas
    // (whitewater == 2) quedan exentas: ahí la lámina cae en vertical con la
    // pared, que para eso tiene poza debajo.
    {
        const float max_ws_slope = 0.85f; // tan de la lámina más empinada
        // Tope físico de la rampa: la lámina nunca se aleja más de esto de su
        // nivel original (≈ profundidad de poza). Sin tope, en tramos
        // empinados largos NO declarados cascada la rampa se encadenaba celda
        // a celda y el agua acababa volando 5-10 m sobre el lecho (las
        // "torres de agua" del feedback 2026-07-08). Donde el tope recorta,
        // el agua baja rota siguiendo el lecho: eso son rápidos (whitewater).
        const float max_ramp_lift = 2.0f;
        for (const size_t i : order) {
            const size_t down = downstream[i];
            if (down == kNone || out.lake[down]) {
                continue; // el lago impone su propia lámina
            }
            if (out.whitewater[i] == 2 || out.whitewater[down] == 2) {
                continue; // cascada declarada: caída vertical legítima
            }
            const float li = out.water_level[i];
            const float ld = out.water_level[down];
            if (std::isnan(li) || std::isnan(ld)) {
                continue;
            }
            const int xi = static_cast<int>(i % static_cast<size_t>(res));
            const int zi = static_cast<int>(i / static_cast<size_t>(res));
            const int xd = static_cast<int>(down % static_cast<size_t>(res));
            const int zd = static_cast<int>(down / static_cast<size_t>(res));
            const float dist = hf.cell_size()
                             * ((xi != xd && zi != zd) ? 1.4142f : 1.0f);
            const float max_drop = max_ws_slope * dist;
            if (li - ld > max_drop) {
                const float ramped = li - max_drop;
                if (ramped - ld > max_ramp_lift) {
                    out.water_level[down] = ld + max_ramp_lift;
                    out.whitewater[down] =
                        std::max(out.whitewater[down], std::uint8_t{1});
                } else {
                    out.water_level[down] = ramped;
                }
            }
        }
    }

    // 4.5) Suavizado de la lámina de río: promedia cada celda de agua NO-lago
    // con sus vecinas de agua (3 pasadas). La superficie de río venía dentada
    // celda a celda (los distintos escritores de riverscape dejaban escalones
    // que se renderizaban como "picos de vértice hacia arriba" — feedback
    // 2026-07-08). Los lagos ya son planos por construcción y se conservan
    // intactos; el promediado de una secuencia monótona (río descendente) la
    // preserva y solo lima los escalones/picos.
    {
        std::vector<float> smooth = out.water_level;
        for (int pass = 0; pass < 3; ++pass) {
            for (int z = 1; z < res - 1; ++z) {
                for (int x = 1; x < res - 1; ++x) {
                    const size_t i = idx(x, z);
                    if (std::isnan(out.water_level[i]) || out.lake[i]) {
                        continue;
                    }
                    // La lámina del remanso la fija el mar, no el flujo: el
                    // promediado con un tramo empinado aguas arriba la
                    // volvería a colgar sobre la boca.
                    if (out.water_level[i] <= cfg.sea_level + kBackwaterPinM) {
                        continue;
                    }
                    float sum = out.water_level[i];
                    int cnt = 1;
                    for (int n = 0; n < 8; ++n) {
                        const size_t ni = idx(x + kDx[n], z + kDz[n]);
                        // Los LAGOS ya NO influyen en el suavizado del río
                        // (feedback 2026-07-08 "río elevado"): antes pesaban x3
                        // y tiraban del desagüe hacia la cota del lago perchado
                        // → el río salía flotando sobre su cauce aguas abajo.
                        // Solo se promedia río-con-río.
                        if (!std::isnan(out.water_level[ni]) && !out.lake[ni]) {
                            sum += out.water_level[ni];
                            ++cnt;
                        }
                    }
                    smooth[i] = sum / static_cast<float>(cnt);
                }
            }
            for (size_t i = 0; i < out.water_level.size(); ++i) {
                if (!std::isnan(out.water_level[i]) && !out.lake[i]) {
                    out.water_level[i] = smooth[i];
                }
            }
        }
    }

    // Invariante final de lámina: fuera de lagos, ningún cauce lleva más de
    // max_sheet de agua sobre su propio lecho ni menos de un mínimo (para que
    // no se hunda bajo el terreno tras el suavizado y deje huecos). Cierra la
    // clase entera de "torres de agua" sin perseguir cada costura de pasada.
    {
        const float max_sheet = 2.5f; // bajado de 3.5 (río elevado, 2026-07-08)
        const float min_sheet = 0.12f;
        for (size_t i = 0; i < out.water_level.size(); ++i) {
            if (std::isnan(out.water_level[i]) || out.lake[i]) {
                continue;
            }
            // Bajo el nivel del mar manda el remanso: un estuario puede llevar
            // más de max_sheet de calado, pero su lámina nunca baja del mar.
            // El río en equilibrio tampoco tiene tope: su lámina es horizontal
            // a lo ancho del cauce y el calado es el de la sección (con tope,
            // la lámina copiaba el lecho y quedaba inclinada de orilla a
            // orilla, metros por debajo de la barra en el lado hondo).
            float upper = graded ? std::numeric_limits<float>::infinity()
                                 : std::max(hf.data()[i] + max_sheet, cfg.sea_level);
            // Tampoco el alóctono, por lo mismo: su cauce lleva más calado que
            // max_sheet. Su techo es la cota de la lámina en el eje, encajada
            // bajo el lecho sin tallar: ninguna pasada posterior puede dejar el
            // agua por encima de su cañón (el «río elevado»).
            if (incised_trunk) {
                upper = std::max(upper, section_level[i]);
            }
            out.water_level[i] = std::max(
                std::clamp(out.water_level[i], hf.data()[i] + min_sheet, upper),
                cfg.sea_level);
        }
    }

    // Sección de los torrentes, con la lámina ya asentada: a lo ancho del
    // cauce mandan la cota y el lecho del eje, no los discos del tallado.
    if (!graded) {
        shape_torrent_sections(hf, out, order, downstream,
                               {threshold, trunk_flow, cfg.sea_level, channel_w, bed0});
    }

    // Nivel de base en la costa (river_mouth): una lámina que llega colgada
    // a la costa se rebaja a cota de mar repartiendo la caída aguas arriba
    // (knickzone), y las bolsas sumergidas del estuario en contacto con el
    // remanso reciben su lámina.
    grade_coastal_knickzones(hf, out, cfg.sea_level);
    flood_estuary_pockets(hf, out, cfg.sea_level);

    // Limpieza final: sin celdas de agua huérfanas (el nacimiento de un río
    // puede pintar una única celda suelta que se ve como un píxel de agua).
    for (int z = 1; z < res - 1; ++z) {
        for (int x = 1; x < res - 1; ++x) {
            const size_t i = idx(x, z);
            if (std::isnan(out.water_level[i])) {
                continue;
            }
            bool has_neighbor = false;
            for (int n = 0; n < 8 && !has_neighbor; ++n) {
                has_neighbor =
                    !std::isnan(out.water_level[idx(x + kDx[n], z + kDz[n])]);
            }
            if (!has_neighbor) {
                out.water_level[i] = kNoWater;
            }
        }
    }

    return out;
}

} // namespace terrain
