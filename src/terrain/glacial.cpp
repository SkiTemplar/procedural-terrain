#include "terrain/glacial.h"

#include <algorithm>
#include <cmath>
#include <execution>
#include <functional>
#include <limits>
#include <numeric>
#include <queue>
#include <utility>

namespace terrain {

namespace {

// ρ·g del hielo (917 kg/m³ · 9,81 m/s²), Pa por metro de espesor.
constexpr float kRhoG = 8997.0f;
// Γ = 2·A·(ρg)^n/(n+2) con n = 3, A = 2,4e-24 s⁻¹Pa⁻³ (hielo temperado,
// Cuffey y Paterson) y un factor de enriquecimiento 3 (hielo con cristales
// orientados y sedimento): q = Γ·H^5·S^3, en m²/año. Cubre también la parte
// del flujo que aporta el deslizamiento, que el cierre de flujo no separa.
constexpr float kGlenGamma = 6.5e-5f;
// Deslizamiento de referencia (Budd): u_b = u_ref·(τ/τ_ref)³·(H_ref/H).
constexpr float kSlideRefMYr = 50.0f;
constexpr float kSlideRefTauPa = 1.0e5f;
constexpr float kSlideRefThicknessM = 500.0f;
// Por debajo de este espesor la presión efectiva deja de bajar: el hielo
// delgado no desliza sin límite (el margen no es una singularidad).
constexpr float kMinNormalThicknessM = 100.0f;
constexpr float kMinIceM = 1.0f;
constexpr float kMaxIceM = 3000.0f;
// Pendiente máxima de la superficie del hielo (un glaciar de pared).
constexpr float kMaxSurfaceSlope = 0.30f;
// Pendiente del relleno de depresiones (m por celda) para que los llanos
// drenen hacia el desagüe.
constexpr float kFillEpsilon = 0.01f;
constexpr int kBisectionSteps = 34;
constexpr float kMinStepYears = 25.0f;

constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();

class IceModel {
public:
    IceModel(int res, float cell_m, const GlacialParams& params)
        : res_(res), cell_(cell_m), p_(params), n_(static_cast<size_t>(res) * res) {
        filled_.resize(n_);
        recv_.resize(n_);
        order_.resize(n_);
        q_in_.resize(n_);
        q_out_.resize(n_);
        attach_.resize(n_);
        thickness_.assign(n_, 0.0f);
        rate_.assign(n_, 0.0f);
        ice_cells_.assign(n_, 1.0f);
        surf_.resize(n_);
        node_slope_.assign(n_, 0.0f);
        node_surface_.assign(n_, 0.0f);
        offset_.resize(n_ + 1);
        members_.resize(n_);
        rows_.resize(static_cast<size_t>(res));
        std::iota(rows_.begin(), rows_.end(), 0);
    }

    // El hielo de una glaciación nueva parte sin espesor previo.
    void reset() {
        std::fill(thickness_.begin(), thickness_.end(), 0.0f);
        std::fill(ice_cells_.begin(), ice_cells_.end(), 1.0f);
    }

    void solve(const std::vector<float>& bed, float ela_m);

    [[nodiscard]] const std::vector<float>& thickness() const { return thickness_; }
    [[nodiscard]] const std::vector<float>& rate() const { return rate_; }

private:
    [[nodiscard]] bool border(size_t i) const {
        const int x = static_cast<int>(i % static_cast<size_t>(res_));
        const int z = static_cast<int>(i / static_cast<size_t>(res_));
        return x == 0 || z == 0 || x == res_ - 1 || z == res_ - 1;
    }

    void fill_to_outlets(const std::vector<float>& bed);
    void route_flux(const std::vector<float>& bed, float ela_m);
    void attach_strips();
    [[nodiscard]] float reach_slope(size_t k, const std::vector<float>& surface) const;
    [[nodiscard]] float closure_surface(size_t k, const std::vector<float>& bed,
                                        float slope) const;
    void erosion_rates(const std::vector<float>& bed);

    int res_;
    float cell_;
    GlacialParams p_;
    size_t n_;
    std::vector<float> filled_;
    std::vector<std::uint32_t> recv_;
    std::vector<std::uint32_t> order_; // de la cota de ruteo más alta a la más baja
    std::vector<float> q_in_;
    std::vector<float> q_out_;
    std::vector<std::uint32_t> attach_; // cauce de hielo al que desagua cada celda
    std::vector<float> thickness_;
    std::vector<float> rate_;
    std::vector<float> ice_cells_; // celdas con hielo en la sección de cada nodo
    std::vector<float> surf_;      // superficie del hielo (lecho fuera del cauce)
    std::vector<float> node_slope_;
    std::vector<float> node_surface_;
    std::vector<std::uint32_t> offset_;
    std::vector<std::uint32_t> members_;
    std::vector<std::uint32_t> nodes_;
    std::vector<int> rows_;
    float min_flux_ = 0.0f;
};

// Relleno por prioridad desde los desagües (borde del grid): el hielo sigue
// la superficie, no el lecho, y sale de cualquier cubeta.
void IceModel::fill_to_outlets(const std::vector<float>& bed) {
    using Item = std::pair<float, std::uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    std::vector<std::uint8_t> queued(n_, 0);
    for (size_t i = 0; i < n_; ++i) {
        if (border(i)) {
            filled_[i] = bed[i];
            queued[i] = 1;
            queue.emplace(bed[i], static_cast<std::uint32_t>(i));
        }
    }
    while (!queue.empty()) {
        const auto [level, i] = queue.top();
        queue.pop();
        const int x = static_cast<int>(i % static_cast<size_t>(res_));
        const int z = static_cast<int>(i / static_cast<size_t>(res_));
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kDx[k];
            const int nz = z + kDz[k];
            if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                continue;
            }
            const size_t ni = static_cast<size_t>(nz) * res_ + nx;
            if (queued[ni]) {
                continue;
            }
            queued[ni] = 1;
            filled_[ni] = std::max(bed[ni], level + kFillEpsilon);
            queue.emplace(filled_[ni], static_cast<std::uint32_t>(ni));
        }
    }
    // Receptor D8 sobre la superficie rellena.
    std::for_each(std::execution::par, rows_.begin(), rows_.end(), [&](int z) {
        for (int x = 0; x < res_; ++x) {
            const size_t i = static_cast<size_t>(z) * res_ + x;
            recv_[i] = static_cast<std::uint32_t>(i);
            if (border(i)) {
                continue;
            }
            float best = 0.0f;
            for (int k = 0; k < 8; ++k) {
                const size_t ni = static_cast<size_t>(z + kDz[k]) * res_ + (x + kDx[k]);
                const float dist = k < 4 ? 1.0f : 1.4142135f;
                const float slope = (filled_[i] - filled_[ni]) / dist;
                if (slope > best) {
                    best = slope;
                    recv_[i] = static_cast<std::uint32_t>(ni);
                }
            }
        }
    });
    std::iota(order_.begin(), order_.end(), 0u);
    std::sort(std::execution::par, order_.begin(), order_.end(),
              [&](std::uint32_t a, std::uint32_t b) { return filled_[a] > filled_[b]; });
}

// Caudal de hielo: acumulación y ablación por altitud de la superficie del
// hielo (lecho + espesor del paso anterior), repartidas ladera abajo.
void IceModel::route_flux(const std::vector<float>& bed, float ela_m) {
    std::fill(q_in_.begin(), q_in_.end(), 0.0f);
    const float cell_area = cell_ * cell_;
    for (const std::uint32_t i : order_) {
        const float alt = bed[i] + thickness_[i] - p_.sea_bed_m;
        const float b = std::clamp(p_.balance_gradient * (alt - ela_m), -p_.ablation_max,
                                   p_.accumulation_max);
        // La ablación actúa sobre toda la superficie del glaciar, no solo sobre
        // la celda del cauce: se multiplica por las celdas con hielo de su
        // sección (la acumulación de las laderas ya llega por el ruteo).
        const float own = b >= 0.0f ? b * cell_area : b * cell_area * ice_cells_[i];
        q_out_[i] = std::max(0.0f, q_in_[i] + own);
        if (recv_[i] != i) {
            q_in_[recv_[i]] += q_out_[i];
        }
    }
}

// Cada celda desagua en el primer cauce de hielo de su camino D8: ahí está su
// sección transversal. Recorrido de abajo arriba para que el receptor ya esté
// resuelto.
void IceModel::attach_strips() {
    for (size_t s = n_; s-- > 0;) {
        const std::uint32_t i = order_[s];
        if (q_out_[i] >= min_flux_) {
            attach_[i] = i;
        } else if (recv_[i] == i) {
            attach_[i] = kNone;
        } else {
            attach_[i] = attach_[recv_[i]];
        }
    }
    std::fill(offset_.begin(), offset_.end(), 0u);
    nodes_.clear();
    for (size_t i = 0; i < n_; ++i) {
        if (attach_[i] != kNone) {
            ++offset_[static_cast<size_t>(attach_[i]) + 1];
        }
        if (attach_[i] == i) {
            nodes_.push_back(static_cast<std::uint32_t>(i));
        }
    }
    for (size_t i = 0; i < n_; ++i) {
        offset_[i + 1] += offset_[i];
    }
    std::vector<std::uint32_t> cursor(offset_.begin(), offset_.end() - 1);
    for (size_t i = 0; i < n_; ++i) {
        if (attach_[i] != kNone) {
            members_[cursor[attach_[i]]++] = static_cast<std::uint32_t>(i);
        }
    }
}

// Pendiente de la superficie a lo largo de un tramo aguas abajo del nodo.
float IceModel::reach_slope(size_t k, const std::vector<float>& surface) const {
    const int steps = std::max(3, static_cast<int>(std::lround(p_.slope_reach_m / cell_)));
    size_t j = k;
    float length = 0.0f;
    for (int s = 0; s < steps; ++s) {
        const size_t r = recv_[j];
        if (r == j) {
            break;
        }
        const bool diagonal = (r % static_cast<size_t>(res_)) != (j % static_cast<size_t>(res_))
                           && (r / static_cast<size_t>(res_)) != (j / static_cast<size_t>(res_));
        length += cell_ * (diagonal ? 1.4142135f : 1.0f);
        j = r;
    }
    if (length <= 0.0f) {
        return p_.min_surface_slope;
    }
    return std::clamp((surface[k] - surface[j]) / length, p_.min_surface_slope,
                      kMaxSurfaceSlope);
}

// Cota de la superficie del hielo en el nodo `k` tal que la sección deja pasar
// su caudal: Σ_celdas dx·Γ·S^n·H^(n+2) = Q.
float IceModel::closure_surface(size_t k, const std::vector<float>& bed, float slope) const {
    const std::uint32_t begin = offset_[k];
    const std::uint32_t end = offset_[k + 1];
    float lowest = std::numeric_limits<float>::max();
    for (std::uint32_t m = begin; m < end; ++m) {
        lowest = std::min(lowest, bed[members_[m]]);
    }
    const float coefficient = cell_ * kGlenGamma * slope * slope * slope;
    const float target = q_out_[k];
    float lo = lowest;
    float hi = lowest + kMaxIceM;
    for (int it = 0; it < kBisectionSteps; ++it) {
        const float mid = 0.5f * (lo + hi);
        float sum = 0.0f;
        for (std::uint32_t m = begin; m < end; ++m) {
            const float h = mid - bed[members_[m]];
            if (h > 0.0f) {
                const float h2 = h * h;
                sum += h2 * h2 * h;
            }
        }
        if (coefficient * sum > target) {
            hi = mid;
        } else {
            lo = mid;
        }
    }
    return 0.5f * (lo + hi);
}

void IceModel::erosion_rates(const std::vector<float>& bed) {
    std::fill(thickness_.begin(), thickness_.end(), 0.0f);
    std::fill(rate_.begin(), rate_.end(), 0.0f);
    std::fill(ice_cells_.begin(), ice_cells_.end(), 1.0f);
    std::for_each(std::execution::par, nodes_.begin(), nodes_.end(), [&](std::uint32_t k) {
        const float s = node_surface_[k];
        const float slope = node_slope_[k];
        float with_ice = 0.0f;
        for (std::uint32_t m = offset_[k]; m < offset_[k + 1]; ++m) {
            const std::uint32_t c = members_[m];
            const float h = std::min(s - bed[c], kMaxIceM);
            if (h < kMinIceM) {
                continue;
            }
            with_ice += 1.0f;
            thickness_[c] = h;
            const float tau = std::min(kRhoG * h * slope, p_.yield_stress_pa);
            const float ratio = tau / kSlideRefTauPa;
            const float sliding = kSlideRefMYr * ratio * ratio * ratio
                                * (kSlideRefThicknessM / std::max(h, kMinNormalThicknessM));
            // Umbral: el hielo solo sobreexcava una fracción de su espesor
            // bajo el labio de la cubeta.
            const float pit = filled_[c] - bed[c];
            const float room = std::clamp(1.0f - pit / (p_.overdeepening_ratio * h), 0.0f, 1.0f);
            rate_[c] = p_.erosion_k * sliding * room;
        }
        ice_cells_[k] = std::max(with_ice, 1.0f);
    });
}

void IceModel::solve(const std::vector<float>& bed, float ela_m) {
    min_flux_ = p_.min_channel_flux;
    fill_to_outlets(bed);
    route_flux(bed, ela_m);
    attach_strips();
    // Primera pasada: la pendiente del hielo se toma de la superficie de
    // ruteo (lecho relleno); segunda: de la superficie del hielo ya resuelta.
    std::for_each(std::execution::par, nodes_.begin(), nodes_.end(), [&](std::uint32_t k) {
        node_slope_[k] = reach_slope(k, filled_);
        node_surface_[k] = closure_surface(k, bed, node_slope_[k]);
    });
    for (size_t i = 0; i < n_; ++i) {
        surf_[i] = bed[i];
    }
    for (const std::uint32_t k : nodes_) {
        surf_[k] = node_surface_[k];
    }
    std::for_each(std::execution::par, nodes_.begin(), nodes_.end(), [&](std::uint32_t k) {
        node_slope_[k] = reach_slope(k, surf_);
        node_surface_[k] = closure_surface(k, bed, node_slope_[k]);
    });
    erosion_rates(bed);
}

} // namespace

GlacialResult glaciate(const std::vector<float>& bed, int res, float cell_m,
                       const GlacialParams& params) {
    GlacialResult out;
    out.bed = bed;
    const size_t n = bed.size();
    out.ice_max.assign(n, 0.0f);
    IceModel ice(res, cell_m, params);
    const double cell_area = static_cast<double>(cell_m) * cell_m;
    for (const float ela : params.ela_m) {
        ice.reset();
        float remaining = params.years_per_cycle;
        while (remaining > 0.0f) {
            ice.solve(out.bed, ela);
            const std::vector<float>& rate = ice.rate();
            const float fastest = *std::max_element(rate.begin(), rate.end());
            if (fastest <= 0.0f) {
                break; // sin hielo con esta ELA
            }
            const float dt = std::min(remaining, std::max(kMinStepYears,
                                                          params.max_step_erosion_m / fastest));
            for (size_t i = 0; i < n; ++i) {
                const float cut = rate[i] * dt;
                out.bed[i] -= cut;
                out.stats.eroded_m3 += static_cast<double>(cut) * cell_area;
                out.ice_max[i] = std::max(out.ice_max[i], ice.thickness()[i]);
            }
            remaining -= dt;
            ++out.stats.steps;
        }
    }
    size_t glaciated = 0;
    for (size_t i = 0; i < n; ++i) {
        out.stats.max_ice_m = std::max(out.stats.max_ice_m, out.ice_max[i]);
        out.stats.max_erosion_m = std::max(out.stats.max_erosion_m, bed[i] - out.bed[i]);
        glaciated += out.ice_max[i] > 0.0f ? 1 : 0;
    }
    out.stats.glaciated_fraction = static_cast<float>(glaciated) / static_cast<float>(n);
    return out;
}

} // namespace terrain
