#include "terrain/foredune.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace terrain {

namespace {

constexpr int kSteps = 48;              // pasos de historia
constexpr float kFluxM2 = 3.1f;         // arena saturada por paso (m³ por metro de frente)
constexpr float kSaturationM = 22.0f;   // fetch de playa seca que satura el viento
constexpr float kTrapM = 9.0f;          // distancia de frenado en planta densa
constexpr float kBareTrap = 0.02f;      // captura de la arena desnuda
constexpr float kPlantReachM = 26.0f;   // la planta avanza esto desde la tierra firme
constexpr float kInlandReachM = 24.0f;  // arena que rebasa la cresta hacia dentro
constexpr float kPlantTopM = 4.5f;      // duna más alta que sostiene la planta
constexpr float kBurialGain = 0.9f;     // vigor extra por metro de enterramiento
constexpr float kMinAboveSeaM = 0.7f;   // por debajo manda el lavado de la ola
constexpr float kRunupM = 1.5f;         // cota a la que la ola deja de alcanzar
constexpr float kReposeTan = 0.60f;     // arena seca, ~31°
constexpr int kReposeSweeps = 24;
constexpr float kOffshoreShare = 0.30f; // brisa marina en costas a sotavento
constexpr float kFar = 1.0e6f;

constexpr int kDx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
constexpr int kDz[8] = {0, 0, 1, -1, 1, 1, -1, -1};

// Distancia chamfer (celdas) a la fuente.
std::vector<float> distance_to(const std::vector<std::uint8_t>& source, int res) {
    std::vector<float> d(source.size());
    std::transform(source.begin(), source.end(), d.begin(),
                   [](std::uint8_t s) { return s != 0 ? 0.0f : kFar; });
    const auto pass = [&](int begin, int end, int s) {
        for (int z = begin; z != end; z += s) {
            for (int x = begin; x != end; x += s) {
                float& c = d[static_cast<std::size_t>(z) * res + x];
                const auto relax = [&](int dx, int dz, float w) {
                    const int nx = x + dx;
                    const int nz = z + dz;
                    if (nx >= 0 && nz >= 0 && nx < res && nz < res) {
                        c = std::min(c, d[static_cast<std::size_t>(nz) * res + nx] + w);
                    }
                };
                relax(-s, 0, 1.0f);
                relax(0, -s, 1.0f);
                relax(-s, -s, 1.4142f);
                relax(s, -s, 1.4142f);
            }
        }
    };
    pass(0, res, 1);
    pass(res - 1, -1, -1);
    return d;
}

// Celda del dominio de la duna con lo que no cambia en la historia.
struct Cell {
    std::size_t index = 0;
    int upwind[2] = {-1, -1}; // celdas del dominio de las que llega la arena
    float share[2] = {0.0f, 0.0f};
    float supply = 0.0f;      // fracción del flujo saturado que da el viento
    float plant = 0.0f;       // vigor inicial de la planta
    bool beach = false;       // arena seca: el viento también carga
};

class DuneField {
public:
    DuneField(const Heightfield& hf, const ForeduneInput& in)
        : hf_(hf), in_(in), res_(hf.resolution()), cell_(hf.cell_size()),
          to_sea_(distance_to(in.sea, res_)), to_anchor_(distance_to(in.anchor, res_)),
          to_sand_(distance_to(in.sand, res_)) {
        collect();
        link();
        deposit_.assign(cells_.size(), 0.0f);
    }

    void run() {
        std::vector<float> flux(cells_.size(), 0.0f);
        for (int step = 0; step < kSteps; ++step) {
            for (std::size_t k = 0; k < cells_.size(); ++k) {
                advance(k, flux);
            }
        }
    }

    const std::vector<Cell>& cells() const { return cells_; }
    const std::vector<float>& deposit() const { return deposit_; }

private:
    void collect() {
        const float inland = kInlandReachM / cell_;
        for (std::size_t i = 0; i < in_.sand.size(); ++i) {
            const bool beach = in_.sand[i] != 0;
            const bool backshore = in_.anchor[i] != 0 && to_sand_[i] <= inland;
            const float above = hf_.data()[i] - in_.sea_level;
            if ((!beach && !backshore) || in_.keep[i] != 0 || above < kMinAboveSeaM) {
                continue;
            }
            Cell c;
            c.index = i;
            c.beach = beach;
            const int x = static_cast<int>(i % static_cast<std::size_t>(res_));
            const int z = static_cast<int>(i / static_cast<std::size_t>(res_));
            const float reach = 1.0f - glm::smoothstep(0.3f, 1.0f, to_anchor_[i] * cell_ / kPlantReachM);
            const float dry = glm::smoothstep(kMinAboveSeaM, kRunupM, above);
            c.plant = reach * dry * in_.vigor(hf_.world_x(x), hf_.world_z(z));
            cells_.push_back(c);
        }
        std::stable_sort(cells_.begin(), cells_.end(), [&](const Cell& a, const Cell& b) {
            return to_sea_[a.index] < to_sea_[b.index];
        });
    }

    // Tierra adentro en la celda: gradiente de la distancia al mar.
    glm::vec2 landward(int x, int z) const {
        const auto d = [&](int cx, int cz) {
            return to_sea_[static_cast<std::size_t>(std::clamp(cz, 0, res_ - 1)) * res_
                           + static_cast<std::size_t>(std::clamp(cx, 0, res_ - 1))];
        };
        const glm::vec2 g{d(x + 3, z) - d(x - 3, z), d(x, z + 3) - d(x, z - 3)};
        const float len = glm::length(g);
        return len > 1e-4f ? g / len : glm::vec2{0.0f};
    }

    // La arena llega de las dos vecinas más próximas al rumbo del viento que
    // están más cerca del mar.
    void link() {
        std::vector<int> slot(in_.sand.size(), -1);
        for (std::size_t k = 0; k < cells_.size(); ++k) {
            Cell& c = cells_[k];
            const int x = static_cast<int>(c.index % static_cast<std::size_t>(res_));
            const int z = static_cast<int>(c.index / static_cast<std::size_t>(res_));
            const glm::vec2 in_dir = landward(x, z);
            const float onshore = std::max(glm::dot(in_.wind, in_dir), 0.0f);
            c.supply = glm::mix(kOffshoreShare, 1.0f, onshore);
            const glm::vec2 course = glm::normalize(in_dir + 0.6f * onshore * in_.wind
                                                    + glm::vec2{1e-6f, 0.0f});
            float best[2] = {0.0f, 0.0f};
            for (int n = 0; n < 8; ++n) {
                const int nx = x + kDx[n];
                const int nz = z + kDz[n];
                if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                    continue;
                }
                const int from = slot[static_cast<std::size_t>(nz) * res_ + nx];
                const glm::vec2 step = -glm::normalize(glm::vec2{kDx[n], kDz[n]});
                const float w = std::max(glm::dot(step, course), 0.0f);
                if (from < 0 || w <= best[1]) {
                    continue;
                }
                const int at = w > best[0] ? 0 : 1;
                if (at == 0) {
                    best[1] = best[0];
                    c.upwind[1] = c.upwind[0];
                }
                best[at] = w;
                c.upwind[at] = from;
            }
            const float total = best[0] + best[1];
            for (int s = 0; s < 2 && total > 0.0f; ++s) {
                c.share[s] = best[s] / total;
            }
            slot[c.index] = static_cast<int>(k);
        }
    }

    void advance(std::size_t k, std::vector<float>& flux) {
        const Cell& c = cells_[k];
        float q = 0.0f;
        for (int s = 0; s < 2; ++s) {
            if (c.upwind[s] >= 0) {
                q += c.share[s] * flux[static_cast<std::size_t>(c.upwind[s])];
            }
        }
        const float sand = deposit_[k];
        const float vigor = c.plant * (1.0f + kBurialGain * sand)
                          * (1.0f - glm::smoothstep(0.6f * kPlantTopM, kPlantTopM, sand));
        const float trap = std::clamp(vigor, kBareTrap, 1.0f);
        if (c.beach) {
            const float saturated = kFluxM2 / static_cast<float>(kSteps) * c.supply;
            q += std::max(saturated - q, 0.0f) * (1.0f - std::exp(-cell_ / kSaturationM))
               * (1.0f - trap);
        }
        const float dropped = q * (1.0f - std::exp(-trap * cell_ / kTrapM));
        deposit_[k] += dropped * kSpread / cell_;
        flux[k] = q - dropped;
    }

    // El flujo es por metro de frente: repartido en la celda da espesor. La
    // historia completa acumula kSpread veces el flujo de referencia.
    static constexpr float kSpread = 26.0f;

    const Heightfield& hf_;
    const ForeduneInput& in_;
    int res_;
    float cell_;
    std::vector<float> to_sea_;
    std::vector<float> to_anchor_;
    std::vector<float> to_sand_;
    std::vector<Cell> cells_;
    std::vector<float> deposit_;
};

// Avalancha: la arena nueva por encima del talud de reposo cae a la vecina
// más baja. Solo se mueve lo depositado; el terreno previo no se toca.
void relax_sand(std::vector<float>& sand, const Heightfield& hf, const std::vector<Cell>& cells,
                const std::vector<std::uint8_t>& keep) {
    const int res = hf.resolution();
    for (int it = 0; it < kReposeSweeps; ++it) {
        bool moved = false;
        for (const Cell& c : cells) {
            if (sand[c.index] <= 0.0f) {
                continue;
            }
            const int x = static_cast<int>(c.index % static_cast<std::size_t>(res));
            const int z = static_cast<int>(c.index / static_cast<std::size_t>(res));
            const float top = hf.data()[c.index] + sand[c.index];
            float worst = 0.0f;
            std::size_t to = c.index;
            for (int n = 0; n < 8; ++n) {
                const int nx = x + kDx[n];
                const int nz = z + kDz[n];
                if (nx < 0 || nz < 0 || nx >= res || nz >= res) {
                    continue;
                }
                const std::size_t j = static_cast<std::size_t>(nz) * res + nx;
                const float reach = hf.cell_size() * (n < 4 ? 1.0f : 1.4142f);
                const float excess = top - hf.data()[j] - sand[j] - kReposeTan * reach;
                if (keep[j] == 0 && excess > worst) {
                    worst = excess;
                    to = j;
                }
            }
            if (to != c.index) {
                const float amount = std::min(0.4f * worst, sand[c.index]);
                sand[c.index] -= amount;
                sand[to] += amount;
                moved = true;
            }
        }
        if (!moved) {
            return;
        }
    }
}

} // namespace

ForeduneStats build_foredunes(Heightfield& hf, const ForeduneInput& in) {
    ForeduneStats stats;
    const std::size_t n = hf.data().size();
    if (in.sea.size() != n || in.sand.size() != n || in.anchor.size() != n || in.keep.size() != n
        || !in.vigor) {
        return stats;
    }
    DuneField field(hf, in);
    field.run();
    std::vector<float> sand(n, 0.0f);
    for (std::size_t k = 0; k < field.cells().size(); ++k) {
        sand[field.cells()[k].index] = field.deposit()[k];
    }
    relax_sand(sand, hf, field.cells(), in.keep);
    const double area = static_cast<double>(hf.cell_size()) * hf.cell_size();
    for (std::size_t i = 0; i < n; ++i) {
        hf.data()[i] += sand[i];
        stats.cells += sand[i] > 0.25f ? 1 : 0;
        stats.max_m = std::max(stats.max_m, sand[i]);
        stats.volume_m3 += area * sand[i];
    }
    return stats;
}

} // namespace terrain
