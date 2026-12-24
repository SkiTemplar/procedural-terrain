#include "terrain/glacial.h"

#include <algorithm>
#include <cmath>
#include <execution>
#include <functional>
#include <future>
#include <limits>
#include <numeric>
#include <queue>
#include <utility>

namespace terrain {

namespace {

// ρ·g del hielo (917 kg/m³ · 9,81 m/s²), Pa por metro de espesor.
constexpr float kRhoG = 8997.0f;
constexpr float kMinIceM = 5.0f;
constexpr float kMaxIceM = 3000.0f;
// Espesor mínimo con que se divide el caudal para sacar la velocidad: el
// hielo muy delgado de una ladera no corre sin límite.
constexpr float kMinFlowThicknessM = 25.0f;
// Velocidad media máxima (m/año): una corriente de hielo rápida.
constexpr float kMaxSpeedMYr = 800.0f;
// Pendiente del relleno de depresiones (m por celda) para que los llanos
// tengan un labio definido.
constexpr float kFillEpsilon = 0.01f;
constexpr float kMinStepYears = 25.0f;
// Lado máximo del grid en el que se resuelve el hielo: el manto es suave a
// la escala de su espesor y no gana nada con celdas de 10 m.
constexpr int kMaxIceRes = 512;
// Rebaje (m) a partir del cual el lecho es ya el pulido por el hielo y no
// conserva la incisión fluvial previa.
constexpr float kPolishedCutM = 60.0f;
// Acoplamiento lateral del hielo: las tensiones longitudinales reparten la
// velocidad sobre unas pocas veces el espesor, así que una celda no corre
// sola. Semiancho (m) del promedio de la velocidad.
constexpr float kCouplingM = 360.0f;
// Pendiente máxima (tan, ~55°) de una pared de roca socavada por el hielo: lo
// que la supera se desprende sobre el glaciar, que se lo lleva. Es lo que
// ensancha la artesa a medida que el eje se ahonda.
constexpr float kWallFailureSlope = 1.45f;
constexpr int kWallFailureSweeps = 3;

constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
constexpr float kDist[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.4142135f, 1.4142135f, 1.4142135f, 1.4142135f};

float smooth01(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

using HeapItem = std::pair<float, std::uint32_t>;
using MinHeap = std::priority_queue<HeapItem, std::vector<HeapItem>, std::greater<>>;

class IceSheet {
public:
    IceSheet(const std::vector<float>& bed, int res, float cell_m, const GlacialParams& params)
        : res_(res), cell_(cell_m), p_(params), n_(static_cast<size_t>(res) * res),
          plastic_m_(params.yield_stress_pa / kRhoG) {
        surface_.resize(n_);
        filled_.resize(n_);
        thickness_.assign(n_, 0.0f);
        flux_in_.resize(n_);
        inflow_.assign(n_, 0.0f);
        rate_.assign(n_, 0.0f);
        done_.resize(n_);
        fill_done_.resize(n_);
        margin_.assign(n_, 0);
        if (p_.inflow_m2_yr > 0.0f) {
            mark_regional_border();
        } else {
            for (int z = 0; z < res_; ++z) {
                for (int x = 0; x < res_; ++x) {
                    if (border(x, z)) {
                        margin_[static_cast<size_t>(z) * res_ + x] = 1;
                    }
                }
            }
        }
        extend_margin_to_calving_line(bed);
    }

    void solve(const std::vector<float>& bed, float ela_m) {
        // Dos frentes de avance independientes sobre el mismo lecho.
        std::future<void> fill = std::async(std::launch::async, [&] { fill_to_margin(bed); });
        plastic_surface(bed);
        fill.get();
        balance_flux(bed, ela_m);
    }

    // Desprendimiento de las paredes socavadas: ninguna celda queda más alta
    // que su vecina cubierta de hielo más la pendiente de rotura de la roca.
    void collapse_walls(std::vector<float>& bed) const {
        for (int sweep = 0; sweep < kWallFailureSweeps; ++sweep) {
            for (int z = 0; z < res_; ++z) {
                for (int x = 0; x < res_; ++x) {
                    const size_t i = static_cast<size_t>(z) * res_ + x;
                    if (margin_[i]) {
                        continue;
                    }
                    float limit = bed[i];
                    for (int k = 0; k < 8; ++k) {
                        const int nx = x + kDx[k];
                        const int nz = z + kDz[k];
                        if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                            continue;
                        }
                        const size_t ni = static_cast<size_t>(nz) * res_ + nx;
                        if (thickness_[ni] >= kMinIceM) {
                            limit = std::min(limit,
                                             bed[ni] + kWallFailureSlope * kDist[k] * cell_);
                        }
                    }
                    bed[i] = limit;
                }
            }
        }
    }

    [[nodiscard]] const std::vector<float>& thickness() const { return thickness_; }
    [[nodiscard]] const std::vector<float>& rate() const { return rate_; }

private:
    [[nodiscard]] bool border(int x, int z) const {
        return x == 0 || z == 0 || x == res_ - 1 || z == res_ - 1;
    }

    // El margen avanza desde el borde por el mar abierto más hondo que el
    // calado en que el frente flota y se desprende: el hielo termina en la
    // costa exterior. Se fija con el relieve preglaciar: lo que el hielo
    // ahonde después sigue cubierto por hielo apoyado en el fondo, y por eso
    // la erosión se anula hacia la boca (umbral del fiordo).
    void extend_margin_to_calving_line(const std::vector<float>& bed) {
        const float calving_bed = p_.sea_bed_m - p_.calving_depth_m;
        std::vector<std::uint32_t> stack;
        for (size_t i = 0; i < n_; ++i) {
            if (margin_[i] && bed[i] < calving_bed) {
                stack.push_back(static_cast<std::uint32_t>(i));
            }
        }
        while (!stack.empty()) {
            const std::uint32_t i = stack.back();
            stack.pop_back();
            const int x = static_cast<int>(i % static_cast<size_t>(res_));
            const int z = static_cast<int>(i / static_cast<size_t>(res_));
            for (int k = 0; k < 8; ++k) {
                const int nx = x + kDx[k];
                const int nz = z + kDz[k];
                if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                    continue;
                }
                const size_t ni = static_cast<size_t>(nz) * res_ + nx;
                if (!margin_[ni] && inflow_[ni] <= 0.0f && bed[ni] < calving_bed) {
                    margin_[ni] = 1;
                    stack.push_back(static_cast<std::uint32_t>(ni));
                }
            }
        }
    }

    // Inlandsis regional: margen (salida) en los bordes que miran a favor del
    // flujo, entrada de caudal en los que miran en contra y líneas de flujo
    // en los laterales.
    void mark_regional_border() {
        constexpr float kFacing = 0.35f;
        for (int z = 0; z < res_; ++z) {
            for (int x = 0; x < res_; ++x) {
                if (!border(x, z)) {
                    continue;
                }
                float nx = x == 0 ? -1.0f : (x == res_ - 1 ? 1.0f : 0.0f);
                float nz = z == 0 ? -1.0f : (z == res_ - 1 ? 1.0f : 0.0f);
                const float len = std::sqrt(nx * nx + nz * nz);
                nx /= len;
                nz /= len;
                const float facing = nx * p_.inflow_dir_x + nz * p_.inflow_dir_z;
                const size_t i = static_cast<size_t>(z) * res_ + x;
                if (facing > kFacing) {
                    margin_[i] = 1;
                } else if (facing < -kFacing) {
                    inflow_[i] = p_.inflow_m2_yr * cell_ * -facing;
                }
            }
        }
    }

    // Superficie de un manto de hielo plástico (Nye): la tensión basal
    // ρ·g·H·|∇s| vale la de fluencia en todas partes, es decir
    // |∇s|·(s − lecho) = τ_y/(ρ·g). Se integra desde el margen hacia dentro
    // por orden de cota (frente de avance): la superficie resultante rellena
    // los valles, adelgaza sobre las crestas y rebosa por los collados.
    void plastic_surface(const std::vector<float>& bed) {
        MinHeap heap;
        std::fill(done_.begin(), done_.end(), std::uint8_t{0});
        for (size_t i = 0; i < n_; ++i) {
            if (margin_[i]) {
                surface_[i] = std::max(bed[i], p_.sea_bed_m + p_.outlet_ice_m);
                heap.emplace(surface_[i], static_cast<std::uint32_t>(i));
            } else {
                surface_[i] = std::numeric_limits<float>::max();
            }
        }
        while (!heap.empty()) {
            const auto [level, i] = heap.top();
            heap.pop();
            if (done_[i]) {
                continue;
            }
            done_[i] = 1;
            const int x = static_cast<int>(i % static_cast<size_t>(res_));
            const int z = static_cast<int>(i / static_cast<size_t>(res_));
            for (int k = 0; k < 8; ++k) {
                const int nx = x + kDx[k];
                const int nz = z + kDz[k];
                if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                    continue;
                }
                const size_t ni = static_cast<size_t>(nz) * res_ + nx;
                if (done_[ni] || margin_[ni]) {
                    continue;
                }
                // (s − lecho_vecino)·(s − s_origen) = distancia·τ_y/(ρ·g).
                const float gap = level - bed[ni];
                const float reach = 4.0f * kDist[k] * cell_ * plastic_m_;
                const float candidate =
                    0.5f * (level + bed[ni] + std::sqrt(gap * gap + reach));
                if (candidate < surface_[ni]) {
                    surface_[ni] = candidate;
                    heap.emplace(candidate, static_cast<std::uint32_t>(ni));
                }
            }
        }
        for (size_t i = 0; i < n_; ++i) {
            thickness_[i] = margin_[i] ? 0.0f : std::clamp(surface_[i] - bed[i], 0.0f, kMaxIceM);
        }
    }

    // Labio de cada cubeta del lecho: relleno por prioridad desde el margen.
    void fill_to_margin(const std::vector<float>& bed) {
        MinHeap heap;
        std::fill(fill_done_.begin(), fill_done_.end(), std::uint8_t{0});
        for (size_t i = 0; i < n_; ++i) {
            if (margin_[i]) {
                filled_[i] = bed[i];
                fill_done_[i] = 1;
                heap.emplace(bed[i], static_cast<std::uint32_t>(i));
            }
        }
        while (!heap.empty()) {
            const auto [level, i] = heap.top();
            heap.pop();
            const int x = static_cast<int>(i % static_cast<size_t>(res_));
            const int z = static_cast<int>(i / static_cast<size_t>(res_));
            for (int k = 0; k < 8; ++k) {
                const int nx = x + kDx[k];
                const int nz = z + kDz[k];
                if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                    continue;
                }
                const size_t ni = static_cast<size_t>(nz) * res_ + nx;
                if (fill_done_[ni]) {
                    continue;
                }
                fill_done_[ni] = 1;
                filled_[ni] = std::max(bed[ni], level + kFillEpsilon);
                heap.emplace(filled_[ni], static_cast<std::uint32_t>(ni));
            }
        }
    }

    // Caudal de balance: en régimen estacionario, por cada punto pasa el
    // balance de masa acumulado aguas arriba. Se reparte entre los vecinos más
    // bajos de la superficie en proporción a H³·Δs (la conductancia del flujo
    // de hielo somero con deslizamiento), así que el hielo grueso del eje de
    // un valle se lleva casi todo y el delgado de los flancos casi nada. La
    // velocidad media es el caudal entre la sección; el lecho se rebaja en
    // proporción a ella donde la base está a la temperatura de fusión.
    void balance_flux(const std::vector<float>& bed, float ela_m) {
        order_.clear();
        for (size_t i = 0; i < n_; ++i) {
            if (!margin_[i]) {
                order_.push_back(static_cast<std::uint32_t>(i));
            }
        }
        std::sort(std::execution::par, order_.begin(), order_.end(),
                  [&](std::uint32_t a, std::uint32_t b) {
                      return surface_[a] != surface_[b] ? surface_[a] > surface_[b] : a < b;
                  });
        flux_in_ = inflow_;
        std::fill(rate_.begin(), rate_.end(), 0.0f);
        const float cell_area = cell_ * cell_;
        for (const std::uint32_t i : order_) {
            const float h = thickness_[i];
            const float altitude = surface_[i] - p_.sea_bed_m;
            const float balance = std::clamp(p_.balance_gradient * (altitude - ela_m),
                                             -p_.ablation_max, p_.accumulation_max);
            const float flux = std::max(0.0f, flux_in_[i] + balance * cell_area);
            if (flux <= 0.0f) {
                continue;
            }
            const int x = static_cast<int>(i % static_cast<size_t>(res_));
            const int z = static_cast<int>(i / static_cast<size_t>(res_));
            float weight[8];
            float total = 0.0f;
            for (int k = 0; k < 8; ++k) {
                weight[k] = 0.0f;
                const int nx = x + kDx[k];
                const int nz = z + kDz[k];
                if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                    continue;
                }
                const size_t ni = static_cast<size_t>(nz) * res_ + nx;
                const float drop = surface_[i] - surface_[ni];
                if (drop <= 0.0f) {
                    continue;
                }
                const float mid = std::max(0.5f * (h + thickness_[ni]), 1.0f);
                weight[k] = mid * mid * mid * drop / kDist[k];
                total += weight[k];
            }
            if (total > 0.0f) {
                for (int k = 0; k < 8; ++k) {
                    if (weight[k] > 0.0f) {
                        const size_t ni = static_cast<size_t>(z + kDz[k]) * res_ + (x + kDx[k]);
                        flux_in_[ni] += flux * weight[k] / total;
                    }
                }
            }
            if (h >= kMinIceM) {
                rate_[i] =
                    std::min(flux / (cell_ * std::max(h, kMinFlowThicknessM)), kMaxSpeedMYr);
            }
        }
        couple_laterally(rate_);
        for (size_t i = 0; i < n_; ++i) {
            if (margin_[i]) {
                rate_[i] = 0.0f; // el promedio no lleva erosión al margen
            }
        }
        for (const std::uint32_t i : order_) {
            const float h = thickness_[i];
            if (h < kMinIceM) {
                rate_[i] = 0.0f;
                continue;
            }
            // Base fría bajo hielo delgado (mesetas: se conservan); templada y
            // deslizante bajo el hielo grueso de los valles.
            const float warm = p_.warm_base_thickness_m > p_.cold_base_thickness_m
                                   ? smooth01(p_.cold_base_thickness_m,
                                              p_.warm_base_thickness_m, h)
                                   : 1.0f;
            // El hielo solo sobreexcava una fracción de su espesor bajo el
            // labio de la cubeta.
            const float pit = filled_[i] - bed[i];
            const float room = std::clamp(1.0f - pit / (p_.overdeepening_ratio * h), 0.0f, 1.0f);
            rate_[i] *= p_.erosion_k * warm * room;
        }
    }

    // Promedio de la velocidad en una ventana de ±kCouplingM (dos pasadas de
    // caja por eje: núcleo triangular).
    void couple_laterally(std::vector<float>& speed) {
        const int radius = static_cast<int>(std::lround(kCouplingM * 0.5f / cell_));
        if (radius < 1) {
            return;
        }
        scratch_.resize(n_);
        std::vector<int> rows(static_cast<size_t>(res_));
        std::iota(rows.begin(), rows.end(), 0);
        const float inv = 1.0f / static_cast<float>(2 * radius + 1);
        const auto box = [&](const std::vector<float>& src, std::vector<float>& dst, bool along_x) {
            std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int line) {
                const auto at = [&](int k) {
                    const int c = std::clamp(k, 0, res_ - 1);
                    return along_x ? src[static_cast<size_t>(line) * res_ + c]
                                   : src[static_cast<size_t>(c) * res_ + line];
                };
                float sum = 0.0f;
                for (int k = -radius; k <= radius; ++k) {
                    sum += at(k);
                }
                for (int k = 0; k < res_; ++k) {
                    const size_t i = along_x ? static_cast<size_t>(line) * res_ + k
                                             : static_cast<size_t>(k) * res_ + line;
                    dst[i] = sum * inv;
                    sum += at(k + radius + 1) - at(k - radius);
                }
            });
        };
        for (int pass = 0; pass < 2; ++pass) {
            box(speed, scratch_, true);
            box(scratch_, speed, false);
        }
    }

    int res_;
    float cell_;
    GlacialParams p_;
    size_t n_;
    float plastic_m_; // τ_y/(ρ·g): |∇s|·H del hielo plástico
    std::vector<std::uint8_t> margin_;
    std::vector<std::uint8_t> done_;
    std::vector<std::uint8_t> fill_done_;
    std::vector<float> surface_;
    std::vector<float> filled_;
    std::vector<float> thickness_;
    std::vector<float> flux_in_;
    std::vector<float> inflow_; // caudal que entra por el borde de tierra adentro
    std::vector<float> rate_;
    std::vector<float> scratch_;
    std::vector<std::uint32_t> order_; // de la superficie más alta a la más baja
};

// Media por bloques de `factor`² celdas (el último bloque puede ser menor).
std::vector<float> downsample(const std::vector<float>& fine, int res, int factor, int coarse_res) {
    std::vector<float> coarse(static_cast<size_t>(coarse_res) * coarse_res);
    for (int cz = 0; cz < coarse_res; ++cz) {
        for (int cx = 0; cx < coarse_res; ++cx) {
            float sum = 0.0f;
            int count = 0;
            for (int z = cz * factor; z < std::min(res, (cz + 1) * factor); ++z) {
                for (int x = cx * factor; x < std::min(res, (cx + 1) * factor); ++x) {
                    sum += fine[static_cast<size_t>(z) * res + x];
                    ++count;
                }
            }
            coarse[static_cast<size_t>(cz) * coarse_res + cx] = sum / static_cast<float>(count);
        }
    }
    return coarse;
}

// Muestra bilineal del grid grueso en la celda fina (x, z).
float sample_coarse(const std::vector<float>& coarse, int coarse_res, int factor, int x, int z) {
    const float fx = std::clamp((static_cast<float>(x) + 0.5f) / static_cast<float>(factor) - 0.5f,
                                0.0f, static_cast<float>(coarse_res - 1));
    const float fz = std::clamp((static_cast<float>(z) + 0.5f) / static_cast<float>(factor) - 0.5f,
                                0.0f, static_cast<float>(coarse_res - 1));
    const int x0 = std::min(static_cast<int>(fx), coarse_res - 2);
    const int z0 = std::min(static_cast<int>(fz), coarse_res - 2);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    const auto at = [&](int cx, int cz) {
        return coarse[static_cast<size_t>(cz) * coarse_res + cx];
    };
    return (at(x0, z0) * (1.0f - tx) + at(x0 + 1, z0) * tx) * (1.0f - tz)
         + (at(x0, z0 + 1) * (1.0f - tx) + at(x0 + 1, z0 + 1) * tx) * tz;
}

struct SheetResult {
    std::vector<float> bed;
    std::vector<float> ice_max;
    int steps = 0;
};

// Glaciaciones sobre el grid en que se resuelve el hielo.
SheetResult glaciate_sheet(const std::vector<float>& bed, int res, float cell_m,
                           const GlacialParams& params) {
    SheetResult out;
    out.bed = bed;
    out.ice_max.assign(bed.size(), 0.0f);
    IceSheet ice(bed, res, cell_m, params);
    for (const float ela : params.ela_m) {
        float remaining = params.years_per_cycle;
        while (remaining > 0.0f) {
            ice.solve(out.bed, ela);
            const std::vector<float>& rate = ice.rate();
            const std::vector<float>& thickness = ice.thickness();
            for (size_t i = 0; i < out.bed.size(); ++i) {
                out.ice_max[i] = std::max(out.ice_max[i], thickness[i]);
            }
            const float fastest = *std::max_element(rate.begin(), rate.end());
            if (fastest <= 0.0f) {
                break; // el hielo de esta ELA no erosiona
            }
            const float dt = std::min(remaining, std::max(kMinStepYears,
                                                          params.max_step_erosion_m / fastest));
            for (size_t i = 0; i < out.bed.size(); ++i) {
                out.bed[i] -= rate[i] * dt;
            }
            ice.collapse_walls(out.bed);
            remaining -= dt;
            ++out.steps;
        }
    }
    return out;
}

} // namespace

GlacialResult glaciate(const std::vector<float>& bed, int res, float cell_m,
                       const GlacialParams& params) {
    GlacialResult out;
    const size_t n = bed.size();
    const int factor = std::max(1, (res + kMaxIceRes - 1) / kMaxIceRes);
    if (factor == 1) {
        SheetResult sheet = glaciate_sheet(bed, res, cell_m, params);
        out.bed = std::move(sheet.bed);
        out.ice_max = std::move(sheet.ice_max);
        out.stats.steps = sheet.steps;
    } else {
        // El hielo se resuelve en un grid más grueso. Donde apenas rebaja, el
        // lecho fino conserva su detalle menos el rebaje; donde talla hondo,
        // el lecho es el pulido por el hielo.
        const int coarse_res = (res + factor - 1) / factor;
        const float coarse_cell = cell_m * static_cast<float>(factor);
        const std::vector<float> coarse = downsample(bed, res, factor, coarse_res);
        const SheetResult sheet = glaciate_sheet(coarse, coarse_res, coarse_cell, params);
        std::vector<float> cut(coarse.size());
        for (size_t i = 0; i < coarse.size(); ++i) {
            cut[i] = coarse[i] - sheet.bed[i];
        }
        out.bed.resize(n);
        out.ice_max.resize(n);
        out.stats.steps = sheet.steps;
        std::vector<int> rows(static_cast<size_t>(res));
        std::iota(rows.begin(), rows.end(), 0);
        std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
            for (int x = 0; x < res; ++x) {
                const size_t i = static_cast<size_t>(z) * res + x;
                const float c = sample_coarse(cut, coarse_res, factor, x, z);
                const float polished = sample_coarse(sheet.bed, coarse_res, factor, x, z);
                const float w = smooth01(0.0f, kPolishedCutM, c);
                out.bed[i] = (bed[i] - c) * (1.0f - w) + polished * w;
                out.ice_max[i] = sample_coarse(sheet.ice_max, coarse_res, factor, x, z);
            }
        });
    }
    const double cell_area = static_cast<double>(cell_m) * cell_m;
    size_t glaciated = 0;
    for (size_t i = 0; i < n; ++i) {
        const float cut = bed[i] - out.bed[i];
        out.stats.max_ice_m = std::max(out.stats.max_ice_m, out.ice_max[i]);
        out.stats.max_erosion_m = std::max(out.stats.max_erosion_m, cut);
        out.stats.eroded_m3 += static_cast<double>(std::max(cut, 0.0f)) * cell_area;
        glaciated += out.ice_max[i] >= kMinIceM ? 1 : 0;
    }
    out.stats.glaciated_fraction = static_cast<float>(glaciated) / static_cast<float>(n);
    return out;
}

} // namespace terrain
