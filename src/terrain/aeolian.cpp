// Autómata de losas de Werner (1995) en variante síncrona y determinista:
// sombra de viento, saltos a sotavento, reptación y avalancha.

#include "terrain/aeolian.h"
#include "terrain/aeolian_grid.h"

#include <atomic>
#include <execution>

namespace terrain::aeolian {

using namespace grid;

namespace {

// Tope de saltos de una losa: con p_bare ≥ 0.1 la probabilidad de seguir en
// vuelo tras 64 saltos es < 1e-3; la que llega al tope se posa ahí.
constexpr int kMaxHops = 64;
// Iteraciones de avalancha por paso del autómata: la que no se completa
// sigue en el paso siguiente (un flujo granular no es instantáneo a la
// escala de una celda de 10 m).
constexpr int kAvalancheItersPerStep = 6;
constexpr int kFinalAvalancheIters = 400;
// Margen bajo la envolvente de sombra para marcar sotavento (el redondeo de
// la interpolación no debe sombrear llanos).
constexpr float kShadowEpsM = 0.05f;
// Pasos entre recálculos de la superficie de referencia de la aceleración.
constexpr int kReferenceEvery = 8;
// Límites del factor de salto por aceleración del viento.
constexpr float kSpeedupMin = 0.2f;
constexpr float kSpeedupMax = 3.0f;
// Dos cajas de semiancho 2 (varianza 2 cada una) = gaussiana de 2 celdas: el
// ruido de losas mide 1-3 celdas y la cara de avalancha, varias más.
constexpr int kGateBlurRadius = 2;
constexpr int kGateBlurPasses = 2;
// Una cara cuya caída forma menos de 60° (coseno 0.5) con algún viento del
// régimen es de sotavento; las demás son barlovento o flancos.
constexpr float kLeeMinCos = 0.5f;
// Segmentos fijos del barrido de sombra (no dependen de los hilos): cada uno
// arranca antes, donde la envolvente ya no llega desde más lejos (cae más
// que todo el relieve), así que el resultado es idéntico al de un barrido
// único.
constexpr int kSweepSegments = 32;

// Finalizador de murmur3: avalancha completa de bits.
constexpr std::uint32_t fmix(std::uint32_t h) {
    h ^= h >> 16u;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13u;
    h *= 0xC2B2AE35u;
    h ^= h >> 16u;
    return h;
}

// RNG contador: el número es función pura de su clave, sin estado compartido
// entre hilos.
constexpr std::uint32_t hash4(std::uint32_t seed, std::uint32_t a, std::uint32_t b,
                              std::uint32_t c) {
    std::uint32_t h = fmix(seed ^ 0x9E3779B9u);
    h = fmix(h ^ (a * 0x27D4EB2Du));
    h = fmix(h ^ (b * 0x165667B1u));
    return fmix(h ^ (c * 0xD3A2646Cu));
}

constexpr float u01(std::uint32_t h) {
    return static_cast<float>(h >> 8u) * (1.0f / 16777216.0f);
}

// Sal de las claves del RNG por uso.
constexpr std::uint32_t kSaltErode = 0u;
constexpr std::uint32_t kSaltStart = 1u;
constexpr std::uint32_t kSaltCreep = 3u;
constexpr std::uint32_t kSaltHop = 8u;

// Estado de trabajo del autómata. `h` (metros) se mantiene al día con cada
// cambio de `sand` (unidades de unit_m).
struct WernerState {
    const WernerParams& p;
    std::vector<std::int32_t>& sand;
    const std::vector<float>& bedrock;
    std::vector<int> rows;
    std::vector<float> h;
    std::vector<float> reference; // superficie suavizada para la aceleración
    std::vector<std::uint8_t> shadow;
    std::vector<std::int32_t> delta;
    std::vector<std::int8_t> target;
    std::vector<std::int32_t> qty;
    std::vector<std::uint8_t> row_check; // filas a evaluar en la avalancha
    std::vector<std::uint8_t> row_sent;  // filas con envíos en la última decisión
    std::vector<float> smooth;           // superficie suavizada del corte de reptación
    std::vector<std::uint8_t> steep;     // 1 = cara de avalancha: no repta
};

void apply_delta(WernerState& st) {
    const int res = st.p.res;
    std::for_each(std::execution::par, st.rows.begin(), st.rows.end(), [&](int z) {
        for (int x = 0; x < res; ++x) {
            const std::size_t i = at(x, z, res);
            if (st.delta[i] != 0) {
                st.sand[i] += st.delta[i];
                st.h[i] += st.p.unit_m * static_cast<float>(st.delta[i]);
                st.delta[i] = 0;
            }
        }
    });
}

// Zona de sombra de viento periódica sobre las alturas actuales.
void shadow_zone(WernerState& st, const WindMode& mode, float tan_shadow) {
    const int res = st.p.res;
    const Sweep s = make_sweep(res, st.p.cell_m, mode.to_x, mode.to_z, tan_shadow);
    const auto [lo, hi] = std::minmax_element(std::execution::par, st.h.begin(), st.h.end());
    const int warm = std::min(
        res, static_cast<int>(std::ceil((*hi - *lo) / std::max(s.drop, 1e-3f))) + 2);
    const int segments = std::min(kSweepSegments, res);
    std::vector<int> seg_ids(static_cast<std::size_t>(segments));
    std::iota(seg_ids.begin(), seg_ids.end(), 0);
    std::for_each(std::execution::par, seg_ids.begin(), seg_ids.end(), [&](int seg) {
        const int begin = seg * res / segments;
        const int end = (seg + 1) * res / segments;
        std::vector<float> prev(static_cast<std::size_t>(res));
        std::vector<float> cur(static_cast<std::size_t>(res));
        // Columna k-ésima en el orden de avance del viento.
        const auto column = [&](int k) { return wrap(s.step > 0 ? k : res - 1 - k, res); };
        const int start = begin - warm;
        for (int m = 0; m < res; ++m) {
            prev[static_cast<std::size_t>(m)] = st.h[sweep_index(s, column(start - 1), m)];
        }
        for (int k = start; k < end; ++k) {
            const int col = column(k);
            const bool record = k >= begin;
            sweep_column(
                s, true, prev, cur, [&](int m) { return st.h[sweep_index(s, col, m)]; },
                [&](int m, float incoming, float hv) {
                    if (record) {
                        st.shadow[sweep_index(s, col, m)] =
                            incoming > hv + kShadowEpsM ? 1 : 0;
                    }
                });
            std::swap(prev, cur);
        }
    });
}

// Media móvil periódica separable (caja de semiancho r) de `src` en `dst`.
void box_blur_periodic(const std::vector<float>& src, std::vector<float>& dst, int res, int r,
                       const std::vector<int>& rows) {
    std::vector<float> tmp(src.size());
    const float inv = 1.0f / static_cast<float>(2 * r + 1);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        float acc = 0.0f;
        for (int k = -r; k <= r; ++k) {
            acc += src[at(wrap(k, res), z, res)];
        }
        for (int x = 0; x < res; ++x) {
            tmp[at(x, z, res)] = acc * inv;
            acc += src[at(wrap(x + r + 1, res), z, res)] - src[at(wrap(x - r, res), z, res)];
        }
    });
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int x) {
        float acc = 0.0f;
        for (int k = -r; k <= r; ++k) {
            acc += tmp[at(x, wrap(k, res), res)];
        }
        for (int z = 0; z < res; ++z) {
            dst[at(x, z, res)] = acc * inv;
            acc += tmp[at(x, wrap(z + r + 1, res), res)] - tmp[at(x, wrap(z - r, res), res)];
        }
    });
}

// Arranque y saltos: cada celda expuesta suelta como mucho una losa,
// decidido con el estado al inicio del paso. La losa salta a sotavento (más
// lejos cuanto más sobresale la celda de su entorno: el viento se acelera al
// remontar la duna) hasta que se posa. Devuelve las unidades movidas.
std::uint64_t transport(WernerState& st, const WindMode& mode, std::uint32_t step) {
    const WernerParams& p = st.p;
    const int res = p.res;
    const auto slab_units = std::max<std::int32_t>(
        1, static_cast<std::int32_t>(std::lround(p.slab_m / p.unit_m)));
    // Pendiente a lo largo del viento: derivada direccional por diferencias
    // centradas (vale igual para cualquier rumbo respecto a la rejilla).
    const float inv_2cell = 1.0f / (2.0f * p.cell_m);
    std::atomic<std::uint64_t> moved{0};
    std::for_each(std::execution::par, st.rows.begin(), st.rows.end(), [&](int z) {
        std::uint64_t row_moved = 0;
        for (int x = 0; x < res; ++x) {
            const std::size_t i = at(x, z, res);
            const auto key = static_cast<std::uint32_t>(i);
            if (st.sand[i] <= 0 || st.shadow[i]) {
                continue;
            }
            // Tensión del viento: altura sobre el entorno más un término en
            // fase con la pendiente a lo largo del viento, que adelanta su
            // máximo a barlovento de la cresta (Jackson y Hunt 1975).
            std::size_t nb[kNbr];
            neighbours(x, z, res, nb);
            const float slope = ((st.h[nb[0]] - st.h[nb[1]]) * mode.to_x
                                 + (st.h[nb[2]] - st.h[nb[3]]) * mode.to_z)
                              * inv_2cell;
            const float rise = st.h[i] - st.reference[i] + p.speedup_slope_m * slope;
            const float erode = p.erode_prob
                * std::clamp(1.0f + p.erosion_speedup * rise, kSpeedupMin, kSpeedupMax);
            if (u01(hash4(p.seed, step, key, kSaltErode)) >= erode) {
                continue;
            }
            const float factor =
                std::clamp(1.0f + p.speedup * rise, kSpeedupMin, kSpeedupMax);
            const float hop = p.hop_m * factor / p.cell_m;
            const float hx = mode.to_x * hop;
            const float hz = mode.to_z * hop;
            // Punto de partida dentro de la celda, desplazado solo a lo largo
            // del viento: sin él los saltos fraccionarios caerían siempre en
            // las mismas celdas; con un desplazamiento lateral, los vientos
            // oblicuos a la rejilla esparcirían la arena de lado y el
            // autómata dejaría de ser isótropo.
            const float start = u01(hash4(p.seed, step, key, kSaltStart)) - 0.5f;
            float px = static_cast<float>(x) + mode.to_x * start;
            float pz = static_cast<float>(z) + mode.to_z * start;
            std::size_t land = i;
            for (int k = 0; k < kMaxHops; ++k) {
                px += hx;
                pz += hz;
                land = at(wrap(static_cast<int>(std::lround(px)), res),
                          wrap(static_cast<int>(std::lround(pz)), res), res);
                const float p_dep = st.shadow[land] ? 1.0f
                                  : (st.sand[land] > 0 ? p.p_sand : p.p_bare);
                if (u01(hash4(p.seed, step, key, kSaltHop + static_cast<std::uint32_t>(k)))
                    < p_dep) {
                    break;
                }
            }
            const std::int32_t q = std::min(st.sand[i], slab_units);
            std::atomic_ref<std::int32_t>(st.delta[land]).fetch_add(q, std::memory_order_relaxed);
            std::atomic_ref<std::int32_t>(st.delta[i]).fetch_sub(q, std::memory_order_relaxed);
            row_moved += static_cast<std::uint64_t>(q);
        }
        moved.fetch_add(row_moved, std::memory_order_relaxed);
    });
    apply_delta(st);
    return moved.load();
}

// ¿Cae a sotavento de algún viento del régimen una ladera de gradiente (dx, dz)?
bool falls_to_lee(const WernerParams& p, float dx, float dz) {
    const float needed = kLeeMinCos * std::sqrt(dx * dx + dz * dz);
    return std::any_of(p.modes.begin(), p.modes.end(), [&](const WindMode& m) {
        return m.weight > 0.0f && -(dx * m.to_x + dz * m.to_z) >= needed;
    });
}

// Marca las caras de avalancha: pendiente suavizada por encima del corte y
// caída a sotavento. Un barlovento empinado no lo sostiene ninguna avalancha:
// si se protegiera, quedaría una meseta con borde en mitad de la ladera.
void mark_steep_faces(WernerState& st) {
    const int res = st.p.res;
    st.smooth = st.h;
    for (int pass = 0; pass < kGateBlurPasses; ++pass) {
        box_blur_periodic(st.smooth, st.smooth, res, kGateBlurRadius, st.rows);
    }
    const float limit = st.p.creep_max_tan * 2.0f * st.p.cell_m;
    std::for_each(std::execution::par, st.rows.begin(), st.rows.end(), [&](int z) {
        std::size_t nb[kNbr];
        for (int x = 0; x < res; ++x) {
            neighbours(x, z, res, nb);
            const float dx = st.smooth[nb[0]] - st.smooth[nb[1]];
            const float dz = st.smooth[nb[2]] - st.smooth[nb[3]];
            const bool face =
                dx * dx + dz * dz >= limit * limit && falls_to_lee(st.p, dx, dz);
            st.steep[at(x, z, res)] = face ? 1 : 0;
        }
    });
}

// ¿Está la arista (i, j) fuera de las caras de avalancha? Simétrica en i y j:
// las dos celdas deciden lo mismo y la masa se conserva.
bool creeps(const WernerState& st, std::size_t i, std::size_t j) {
    if (st.p.creep_smooth_gate) {
        return !st.steep[i] && !st.steep[j];
    }
    return std::abs(st.h[i] - st.h[j]) <= st.p.creep_max_tan * st.p.cell_m;
}

// Unidades que reptan de i a j (i más alta) por la arista (i, j): fracción
// `creep` del desnivel, con redondeo estocástico de clave simétrica (las dos
// celdas calculan el mismo valor) y sin vaciar la celda (cuarto de su arena
// por arista ortogonal).
std::int32_t creep_flux(const WernerState& st, std::size_t i, std::size_t j,
                        std::uint32_t step) {
    const float drop = st.h[i] - st.h[j];
    if (drop <= 0.0f || st.sand[i] <= 0 || !creeps(st, i, j)) {
        return 0;
    }
    const auto lo = static_cast<std::uint32_t>(std::min(i, j));
    const auto hi = static_cast<std::uint32_t>(std::max(i, j));
    const float units = st.p.creep * drop / st.p.unit_m
                      + u01(hash4(st.p.seed ^ kSaltCreep, step, lo, hi));
    return std::min(static_cast<std::int32_t>(units), st.sand[i] / 4);
}

// Reptación: difusión de la arena hacia las vecinas ortogonales más bajas
// (granos que ruedan y reptan fuera del salto), con flujos por arista
// calculados igual desde los dos lados: conserva la masa exactamente.
void creep(WernerState& st, std::uint32_t step) {
    const int res = st.p.res;
    if (st.p.creep_smooth_gate) {
        mark_steep_faces(st);
    }
    std::for_each(std::execution::par, st.rows.begin(), st.rows.end(), [&](int z) {
        std::size_t nb[kNbr];
        for (int x = 0; x < res; ++x) {
            const std::size_t i = at(x, z, res);
            neighbours(x, z, res, nb);
            std::int32_t d = 0;
            for (int k = 0; k < 4; ++k) {
                d += creep_flux(st, nb[k], i, step) - creep_flux(st, i, nb[k], step);
            }
            st.delta[i] = d;
        }
    });
    apply_delta(st);
}

// Avalancha síncrona: cada celda con arena por encima del reposo respecto a
// su vecina más empinada le cede la mitad del exceso (al menos una unidad).
// Las entradas se recogen por vecindad (gather): no depende del orden. Solo
// se evalúan las filas marcadas en `row_check` (las demás no han cambiado
// desde la última evaluación estable). Devuelve si se movió algo.
bool avalanche_decide(WernerState& st, float repose_tan) {
    const WernerParams& p = st.p;
    const int res = p.res;
    const float lim_ortho = repose_tan * p.cell_m;
    const float lim_diag = lim_ortho * kDist[4];
    std::atomic<bool> moved{false};
    std::for_each(std::execution::par, st.rows.begin(), st.rows.end(), [&](int z) {
        st.row_sent[static_cast<std::size_t>(z)] = 0;
        if (!st.row_check[static_cast<std::size_t>(z)]) {
            return;
        }
        bool row_moved = false;
        std::size_t nb[kNbr];
        for (int x = 0; x < res; ++x) {
            const std::size_t i = at(x, z, res);
            if (st.sand[i] <= 0) {
                continue;
            }
            neighbours(x, z, res, nb);
            float best_excess = 0.0f;
            float best_grad = 0.0f;
            int best = -1;
            for (int d = 0; d < kNbr; ++d) {
                const float drop = st.h[i] - st.h[nb[d]];
                const float excess = drop - (d < 4 ? lim_ortho : lim_diag);
                const float grad = drop / kDist[d];
                if (excess > 0.0f && grad > best_grad) {
                    best_grad = grad;
                    best_excess = excess;
                    best = d;
                }
            }
            if (best >= 0) {
                const auto half = static_cast<std::int32_t>(best_excess / (2.0f * p.unit_m));
                st.target[i] = static_cast<std::int8_t>(best);
                st.qty[i] = std::min(st.sand[i], std::max<std::int32_t>(1, half));
                row_moved = true;
            }
        }
        if (row_moved) {
            st.row_sent[static_cast<std::size_t>(z)] = 1;
            moved.store(true, std::memory_order_relaxed);
        }
    });
    return moved.load();
}

// ¿Hay alguna fila emisora a distancia <= r (periódica) de la fila z?
bool sent_near(const WernerState& st, int z, int r) {
    for (int k = -r; k <= r; ++k) {
        if (st.row_sent[static_cast<std::size_t>(wrap(z + k, st.p.res))]) {
            return true;
        }
    }
    return false;
}

void avalanche_apply(WernerState& st) {
    const int res = st.p.res;
    std::for_each(std::execution::par, st.rows.begin(), st.rows.end(), [&](int z) {
        if (!sent_near(st, z, 1)) {
            return;
        }
        std::size_t nb[kNbr];
        for (int x = 0; x < res; ++x) {
            const std::size_t i = at(x, z, res);
            neighbours(x, z, res, nb);
            std::int32_t d = -st.qty[i];
            for (int k = 0; k < kNbr; ++k) {
                if (st.target[nb[k]] == kOpposite[k]) {
                    d += st.qty[nb[k]];
                }
            }
            st.delta[i] = d;
        }
    });
    apply_delta(st);
    // Invariante: fuera de una decisión no hay envíos pendientes. La
    // siguiente evaluación solo mira las filas cuyo entorno ha cambiado.
    std::for_each(std::execution::par, st.rows.begin(), st.rows.end(), [&](int z) {
        if (st.row_sent[static_cast<std::size_t>(z)]) {
            for (int x = 0; x < res; ++x) {
                st.target[at(x, z, res)] = -1;
                st.qty[at(x, z, res)] = 0;
            }
        }
    });
    std::for_each(std::execution::par, st.rows.begin(), st.rows.end(), [&](int z) {
        st.row_check[static_cast<std::size_t>(z)] = sent_near(st, z, 2) ? 1 : 0;
    });
}

// Avalancha hasta `max_iters` iteraciones o hasta que no se mueva nada.
void avalanche(WernerState& st, float repose_tan, int max_iters) {
    std::fill(st.row_check.begin(), st.row_check.end(), std::uint8_t{1});
    for (int it = 0; it < max_iters; ++it) {
        if (!avalanche_decide(st, repose_tan)) {
            return;
        }
        avalanche_apply(st);
    }
}

} // namespace

std::size_t active_mode(const WernerParams& p, int step) {
    if (p.modes.size() <= 1) {
        return 0;
    }
    float total = 0.0f;
    for (const WindMode& m : p.modes) {
        total += std::max(m.weight, 0.0f);
    }
    const int cycle = std::max(p.cycle_steps, 1);
    const float phase = static_cast<float>(step % cycle) / static_cast<float>(cycle) * total;
    float acc = 0.0f;
    for (std::size_t k = 0; k < p.modes.size(); ++k) {
        acc += std::max(p.modes[k].weight, 0.0f);
        if (phase < acc) {
            return k;
        }
    }
    return p.modes.size() - 1;
}

std::uint64_t run_werner(std::vector<std::int32_t>& sand, const std::vector<float>& bedrock,
                         const WernerParams& p) {
    const int res = p.res;
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    if (res < 4 || sand.size() != n || (!bedrock.empty() && bedrock.size() != n)
        || p.modes.empty() || p.unit_m <= 0.0f) {
        return 0;
    }
    WernerState st{p,
                   sand,
                   bedrock,
                   iota_rows(res),
                   std::vector<float>(n),
                   std::vector<float>(n),
                   std::vector<std::uint8_t>(n),
                   std::vector<std::int32_t>(n, 0),
                   std::vector<std::int8_t>(n, -1),
                   std::vector<std::int32_t>(n, 0),
                   std::vector<std::uint8_t>(static_cast<std::size_t>(res), 1),
                   std::vector<std::uint8_t>(static_cast<std::size_t>(res), 0),
                   {},
                   std::vector<std::uint8_t>(p.creep_smooth_gate ? n : 0)};
    for (std::size_t i = 0; i < n; ++i) {
        st.h[i] = (bedrock.empty() ? 0.0f : bedrock[i]) + p.unit_m * static_cast<float>(sand[i]);
    }
    st.reference = st.h;
    const int ref_radius = std::clamp(
        static_cast<int>(std::lround(p.speedup_radius_m / p.cell_m)), 1, res / 2 - 1);
    const float tan_shadow = std::tan(p.shadow_deg * kDegToRad);
    const float tan_repose = std::tan(p.repose_deg * kDegToRad);
    std::uint64_t moved_total = 0;
    for (int step = 0; step < p.steps; ++step) {
        const auto ustep = static_cast<std::uint32_t>(step);
        const WindMode& mode = p.modes[active_mode(p, step)];
        if ((p.speedup != 0.0f || p.erosion_speedup != 0.0f) && step % kReferenceEvery == 0) {
            box_blur_periodic(st.h, st.reference, res, ref_radius, st.rows);
        }
        shadow_zone(st, mode, tan_shadow);
        moved_total += transport(st, mode, ustep);
        if (p.creep > 0.0f) {
            creep(st, ustep);
        }
        avalanche(st, tan_repose, kAvalancheItersPerStep);
    }
    // Estado final estable: la avalancha pendiente se completa.
    avalanche(st, tan_repose, kFinalAvalancheIters);
    return moved_total;
}

} // namespace terrain::aeolian
