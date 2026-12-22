#include "terrain/floodplain_streams.h"

#include "terrain/hydraulic_geometry.h"

#include <glm/common.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <execution>
#include <limits>

namespace terrain::floodplain {

namespace {

constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
// Espaciado de nodos, radio de corta y distancia de decaimiento en anchuras:
// las proporciones con las que se simula el río.
constexpr float kNodeSpacingWidths = 0.4f;
constexpr float kDecayWidths = 1.5f;
constexpr float kCutoffWidths = 1.2f;
constexpr float kCutoffArcWidths = 5.0f;
// Suavizado de la ruta D8 de partida (pasadas binomiales): sigma de unas
// cuatro anchuras, que borra los quiebros de 45° y conserva el recorrido.
constexpr int kRouteSmoothPasses = 200;
// Calado mínimo del lecho tallado: el que la rejilla transmite al D8 fino.
constexpr float kMinDepthM = 0.6f;
// Semiancho mínimo de la sección tallada (celdas): con menos, el lecho se
// corta en pozas al muestrearlo.
constexpr float kMinHalfWidthCells = 1.5f;
// Talud del valle encajado cuando el arroyo corta terreno alto y su alcance.
constexpr float kWallTan = 0.35f;
constexpr float kWallReachCells = 4.0f;
// Un lago rebosa en crecida, no desagua por un cauce tallado: el lecho pierde
// su calado al acercarse a él y el vertedero conserva su cota.
constexpr float kPondedM = 0.15f;
constexpr float kLakeTaperM = 150.0f;
// Sonda de la orilla que se erosiona, en anchuras desde el eje.
constexpr float kBankProbeWidths = 0.75f;
constexpr int kJoinSmoothNodes = 8;
constexpr int kJoinSmoothPasses = 12;

// Tramo de arroyo, de la cabecera a la celda en la que entra en su colector.
struct Stem {
    std::vector<std::uint32_t> path;
    std::size_t parent = 0;           // tramo colector (el propio = el río)
    float width_m = 0.0f;
    float depth_m = 0.0f;
    std::vector<glm::vec2> axis;
    std::vector<float> bed_m;         // cota del lecho por nodo
};

class Network {
public:
    Network(const Grid& grid, const std::vector<float>& z, const DrainageView& d,
            const std::vector<glm::vec2>& river_axis, const StreamParams& p)
        : grid_(grid), z_(z), d_(d), p_(p), river_(river_mask(river_axis)) {
        find_stems();
        hand_ = height_above_drainage();
    }

    void migrate(const Heterogeneity& heterogeneity, const meander::BankDisturbance& disturbance);
    [[nodiscard]] std::vector<float> carve();

private:
    [[nodiscard]] std::size_t res() const { return static_cast<std::size_t>(grid_.res); }
    [[nodiscard]] glm::vec2 center(std::uint32_t i) const {
        return grid_.origin + grid_.cell_m * glm::vec2{static_cast<float>(i % res()),
                                                       static_cast<float>(i / res())};
    }
    // Celda más próxima; kNone fuera de la rejilla.
    [[nodiscard]] std::uint32_t cell_of(glm::vec2 p) const {
        const glm::vec2 g = (p - grid_.origin) / grid_.cell_m;
        const long x = std::lround(g.x);
        const long y = std::lround(g.y);
        if (x < 0 || y < 0 || x >= grid_.res || y >= grid_.res) {
            return kNone;
        }
        return static_cast<std::uint32_t>(static_cast<std::size_t>(y) * res()
                                          + static_cast<std::size_t>(x));
    }
    [[nodiscard]] bool is_stream(std::uint32_t i) const {
        return d_.area_m2[i] >= p_.min_area_m2 && !river_[i];
    }
    // Celdas con centro a menos de `radius` del segmento a-b: fn(celda, d, t).
    template <typename Fn>
    void for_cells_near(glm::vec2 a, glm::vec2 b, float radius, const Fn& fn) const;

    [[nodiscard]] std::vector<std::uint8_t> river_mask(const std::vector<glm::vec2>& axis) const;
    void find_stems();
    void trace_stem(std::uint32_t outlet, std::size_t parent);
    [[nodiscard]] std::vector<float> height_above_drainage() const;
    void migrate_stem(Stem& s, const Heterogeneity& heterogeneity,
                      const meander::BankDisturbance& disturbance) const;
    [[nodiscard]] std::vector<float> bed_profile(const Stem& s) const;
    void join(std::size_t k, const std::vector<std::uint8_t>& taken);
    void carve_stem(const Stem& s, std::vector<float>& z, std::vector<std::uint8_t>& taken) const;

    Grid grid_;
    const std::vector<float>& z_;
    DrainageView d_;
    StreamParams p_;
    std::vector<std::uint8_t> river_;
    std::vector<float> hand_;
    std::vector<Stem> stems_;  // el colector va siempre antes que sus afluentes
};

template <typename Fn>
void Network::for_cells_near(glm::vec2 a, glm::vec2 b, float radius, const Fn& fn) const {
    const float last = static_cast<float>(grid_.res - 1);
    const glm::vec2 lo = glm::ceil((glm::min(a, b) - radius - grid_.origin) / grid_.cell_m);
    const glm::vec2 hi = glm::floor((glm::max(a, b) + radius - grid_.origin) / grid_.cell_m);
    const glm::vec2 ab = b - a;
    const float len2 = std::max(glm::dot(ab, ab), 1e-6f);
    for (float z = std::max(lo.y, 0.0f); z <= std::min(hi.y, last); z += 1.0f) {
        for (float x = std::max(lo.x, 0.0f); x <= std::min(hi.x, last); x += 1.0f) {
            const glm::vec2 c = grid_.origin + grid_.cell_m * glm::vec2{x, z};
            const float t = std::clamp(glm::dot(c - a, ab) / len2, 0.0f, 1.0f);
            const float d = glm::length(c - (a + t * ab));
            if (d <= radius) {
                fn(static_cast<std::size_t>(z) * res() + static_cast<std::size_t>(x), d, t);
            }
        }
    }
}

std::vector<std::uint8_t> Network::river_mask(const std::vector<glm::vec2>& axis) const {
    std::vector<std::uint8_t> mask(z_.size(), 0);
    for (std::size_t a = 0; a + 1 < axis.size(); ++a) {
        for_cells_near(axis[a], axis[a + 1], p_.river_half_width_m,
                       [&](std::size_t i, float, float) { mask[i] = 1; });
    }
    return mask;
}

// Sigue aguas arriba al donante de más área; los demás donantes quedan como
// desembocaduras de sus propios tramos.
void Network::trace_stem(std::uint32_t outlet, std::size_t parent) {
    Stem s;
    s.parent = parent;
    s.path.push_back(d_.receiver[outlet]);
    for (std::uint32_t c = outlet; c != kNone;) {
        s.path.push_back(c);
        std::uint32_t best = kNone;
        const int x = static_cast<int>(c % res());
        const int z = static_cast<int>(c / res());
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int nx = x + dx;
                const int nz = z + dz;
                if ((dx == 0 && dz == 0) || nx < 0 || nz < 0 || nx >= grid_.res || nz >= grid_.res) {
                    continue;
                }
                const auto j = static_cast<std::uint32_t>(static_cast<std::size_t>(nz) * res()
                                                          + static_cast<std::size_t>(nx));
                if (d_.receiver[j] == c && is_stream(j)
                    && (best == kNone || d_.area_m2[j] > d_.area_m2[best])) {
                    best = j;
                }
            }
        }
        c = best;
    }
    std::reverse(s.path.begin(), s.path.end());
    const float q = hydraulics::bankfull_discharge_m3s(d_.area_m2[s.path[s.path.size() / 2]]);
    s.width_m = std::max(hydraulics::regime_width_m(q), p_.min_width_cells * grid_.cell_m);
    s.depth_m = std::max(1.5f * hydraulics::regime_depth_m(q), kMinDepthM);
    stems_.push_back(std::move(s));
}

void Network::find_stems() {
    std::vector<std::uint8_t> traced(z_.size(), 0);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(z_.size()); ++i) {
        const std::uint32_t r = d_.receiver[i];
        if (is_stream(i) && r != i && !is_stream(r)) {
            trace_stem(i, stems_.size());
        }
    }
    for (std::size_t k = 0; k < stems_.size(); ++k) {
        for (const std::uint32_t c : stems_[k].path) {
            traced[c] = 1;
        }
        // Afluentes: donantes de corriente que el tramo no ha recorrido.
        const std::vector<std::uint32_t> path(stems_[k].path.begin(), stems_[k].path.end() - 1);
        for (const std::uint32_t c : path) {
            const int x = static_cast<int>(c % res());
            const int z = static_cast<int>(c / res());
            for (int n = 0; n < 9; ++n) {
                const int nx = x + n % 3 - 1;
                const int nz = z + n / 3 - 1;
                if (nx < 0 || nz < 0 || nx >= grid_.res || nz >= grid_.res) {
                    continue;
                }
                const auto j = static_cast<std::uint32_t>(static_cast<std::size_t>(nz) * res()
                                                          + static_cast<std::size_t>(nx));
                if (d_.receiver[j] == c && is_stream(j) && !traced[j]) {
                    trace_stem(j, k);
                }
            }
        }
    }
}

// Altura de cada celda sobre el cauce al que drena (HAND, Rennó et al. 2008,
// definido precisamente en la tierra firme amazónica).
std::vector<float> Network::height_above_drainage() const {
    std::vector<std::uint32_t> root(z_.size(), kNone);
    std::vector<float> hand(z_.size(), 0.0f);
    std::vector<std::uint32_t> trail;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(z_.size()); ++i) {
        std::uint32_t c = i;
        trail.clear();
        while (root[c] == kNone && d_.receiver[c] != c && !is_stream(c) && !river_[c]) {
            trail.push_back(c);
            c = d_.receiver[c];
        }
        const std::uint32_t r = root[c] == kNone ? c : root[c];
        root[c] = r;
        for (const std::uint32_t t : trail) {
            root[t] = r;
        }
        hand[i] = std::max(z_[i] - d_.filled_m[r], 0.0f);
    }
    return hand;
}

void Network::migrate_stem(Stem& s, const Heterogeneity& heterogeneity,
                           const meander::BankDisturbance& disturbance) const {
    meander::Params mp;
    mp.width_m = s.width_m;
    mp.decay_length_m = kDecayWidths * s.width_m;
    mp.cutoff_distance_m = kCutoffWidths * s.width_m;
    mp.cutoff_min_arc_m = kCutoffArcWidths * s.width_m;
    mp.node_spacing_m = kNodeSpacingWidths * s.width_m;
    mp.migration_m_yr = p_.migration_widths_yr * s.width_m;
    mp.dt_yr = p_.dt_yr;
    meander::Channel ch;
    for (const std::uint32_t c : s.path) {
        ch.axis.push_back(center(c));
    }
    meander::resample(ch.axis, mp.node_spacing_m);
    for (int pass = 0; pass < kRouteSmoothPasses; ++pass) {
        const std::vector<glm::vec2> prev = ch.axis;
        for (std::size_t i = 1; i + 1 < prev.size(); ++i) {
            ch.axis[i] = 0.25f * prev[i - 1] + 0.5f * prev[i] + 0.25f * prev[i + 1];
        }
    }
    // Orilla más alta que el calado: el mismo caudal sólido la hace retroceder
    // menos (Hickin y Nanson 1984).
    const meander::BankErodibility erodibility = [&](glm::vec2 node, glm::vec2 outward) {
        const std::uint32_t c = cell_of(node + outward * (kBankProbeWidths * s.width_m));
        const float height = c == kNone ? 0.0f : hand_[c];
        return (heterogeneity ? heterogeneity(node) : 1.0f) * s.depth_m / (s.depth_m + height);
    };
    // La perturbación llega en fracción de la tasa de migración del arroyo.
    const meander::BankDisturbance scaled = [&](glm::vec2 node, float t) {
        return disturbance ? mp.migration_m_yr * disturbance(node, t) : 0.0f;
    };
    const int steps = static_cast<int>(std::lround(p_.duration_yr / p_.dt_yr));
    for (int k = 0; k < steps; ++k) {
        static_cast<void>(meander::step(ch, mp, erodibility, scaled));
    }
    s.axis = std::move(ch.axis);
    s.bed_m = bed_profile(s);
}

// Cada tramo migra por su cuenta: el resultado no depende del reparto.
void Network::migrate(const Heterogeneity& heterogeneity,
                      const meander::BankDisturbance& disturbance) {
    std::for_each(std::execution::par, stems_.begin(), stems_.end(),
                  [&](Stem& s) { migrate_stem(s, heterogeneity, disturbance); });
}

// Lecho por nodo: el perfil de la ruta de drenaje (monótono) repartido en la
// longitud del eje migrado, menos el calado del arroyo.
std::vector<float> Network::bed_profile(const Stem& s) const {
    const std::size_t n = s.path.size();
    std::vector<float> arc(n, 0.0f);
    std::vector<float> lake(n, kLakeTaperM);  // distancia al lago más próximo
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t c = s.path[i];
        const float ds = i == 0 ? 0.0f : glm::length(center(c) - center(s.path[i - 1]));
        arc[i] = i == 0 ? 0.0f : arc[i - 1] + ds;
        lake[i] = d_.filled_m[c] - z_[c] > kPondedM ? 0.0f
                : i == 0 ? kLakeTaperM
                         : std::min(lake[i - 1] + ds, kLakeTaperM);
    }
    for (std::size_t i = n - 1; i-- > 0;) {
        lake[i] = std::min(lake[i], lake[i + 1] + arc[i + 1] - arc[i]);
    }
    std::vector<float> bed(s.axis.size());
    std::size_t j = 0;
    for (std::size_t k = 0; k < bed.size(); ++k) {
        const float target = arc.back() * static_cast<float>(k)
                           / static_cast<float>(std::max<std::size_t>(bed.size() - 1, 1));
        while (j + 2 < n && arc[j + 1] < target) {
            ++j;
        }
        const float t = std::clamp((target - arc[j]) / std::max(arc[j + 1] - arc[j], 1e-6f),
                                   0.0f, 1.0f);
        const float dl = std::lerp(lake[j], lake[j + 1], t) / kLakeTaperM;
        bed[k] = std::lerp(d_.filled_m[s.path[j]], d_.filled_m[s.path[j + 1]], t)
               - s.depth_m * dl * dl * (3.0f - 2.0f * dl);
    }
    return bed;
}

// Desembocadura del tramo `k`: donde su eje toca por primera vez un cauce ya
// tallado. Si su colector se ha alejado al migrar, el afluente se alarga
// hasta el punto más cercano de él.
void Network::join(std::size_t k, const std::vector<std::uint8_t>& taken) {
    Stem& s = stems_[k];
    for (std::size_t i = 1; i < s.axis.size(); ++i) {
        const std::uint32_t c = cell_of(s.axis[i]);
        if (c != kNone && taken[c]) {
            s.axis.resize(i + 1);
            s.bed_m.resize(i + 1);
            return;
        }
    }
    const std::vector<glm::vec2>& target = stems_[s.parent].axis;
    if (s.parent == k || target.empty() || s.axis.empty()) {
        return;
    }
    const auto near = std::min_element(target.begin(), target.end(), [&](glm::vec2 a, glm::vec2 b) {
        return glm::length(a - s.axis.back()) < glm::length(b - s.axis.back());
    });
    const glm::vec2 from = s.axis.back();
    const float step = kNodeSpacingWidths * s.width_m;
    const int extra = std::max(1, static_cast<int>(glm::length(*near - from) / step));
    const std::size_t end = s.axis.size() - 1;
    for (int e = 1; e <= extra; ++e) {
        s.axis.push_back(glm::mix(from, *near, static_cast<float>(e) / static_cast<float>(extra)));
        s.bed_m.push_back(s.bed_m[end]);
    }
    const std::size_t lo = end > kJoinSmoothNodes ? end - kJoinSmoothNodes : 1;
    for (int pass = 0; pass < kJoinSmoothPasses; ++pass) {
        for (std::size_t i = lo; i + 1 < s.axis.size(); ++i) {
            s.axis[i] = 0.5f * s.axis[i] + 0.25f * (s.axis[i - 1] + s.axis[i + 1]);
        }
    }
}

void Network::carve_stem(const Stem& s, std::vector<float>& z,
                         std::vector<std::uint8_t>& taken) const {
    const float half = std::max(0.5f * s.width_m, kMinHalfWidthCells * grid_.cell_m);
    const float reach = half + kWallReachCells * grid_.cell_m;
    for (std::size_t a = 0; a + 1 < s.axis.size(); ++a) {
        for_cells_near(s.axis[a], s.axis[a + 1], reach, [&](std::size_t i, float d, float t) {
            if (d <= grid_.cell_m) {
                taken[i] = 1;
            }
            if (river_[i]) {
                return;
            }
            const float r = std::min(d / half, 1.0f);
            const float ground = std::lerp(s.bed_m[a], s.bed_m[a + 1], t) + s.depth_m * r * r
                               + kWallTan * std::max(d - half, 0.0f);
            z[i] = std::min(z[i], ground);
        });
    }
}

std::vector<float> Network::carve() {
    std::vector<float> z = z_;
    std::vector<std::uint8_t> taken = river_;
    for (std::size_t k = 0; k < stems_.size(); ++k) {
        join(k, taken);
        carve_stem(stems_[k], z, taken);
    }
    return z;
}

} // namespace

std::vector<float> carve_streams(const Grid& grid, const std::vector<float>& z,
                                 const DrainageView& drainage,
                                 const std::vector<glm::vec2>& river_axis, const StreamParams& p,
                                 const Heterogeneity& heterogeneity,
                                 const meander::BankDisturbance& disturbance) {
    Network net(grid, z, drainage, river_axis, p);
    net.migrate(heterogeneity, disturbance);
    return net.carve();
}

} // namespace terrain::floodplain
