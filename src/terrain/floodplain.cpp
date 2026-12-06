#include "terrain/floodplain.h"

#include <algorithm>
#include <cmath>
#include <execution>
#include <limits>
#include <numeric>

namespace terrain::floodplain {

namespace {

constexpr float kInf = std::numeric_limits<float>::max();
// Celda de la rejilla gruesa de distancias al cauce (m): el desbordamiento
// decae en cientos de metros, así que basta con ~40 m.
constexpr float kCoarseCellM = 40.0f;
// Franja alrededor del eje que se rasteriza en cada registro, en anchuras:
// semiancho del cauce más lo que puede migrar entre dos registros.
constexpr float kBandWidths = 0.5f;
// La orilla que se erosiona se muestrea a esta fracción de anchura del eje.
constexpr float kBankProbeWidths = 0.75f;
// Sección asimétrica en las curvas: el thalweg va hacia la orilla que el cauce
// erosiona, en proporción a la tasa adimensional de migración (el exceso de
// velocidad junto a la orilla de Ikeda-Parker-Sawai, que arrastra el desfase
// aguas abajo de la curvatura). Con la curvatura local el lado hondo quedaba
// a veces contra la barra recién depositada. Orilla que retrocede escarpada,
// barra de punta tendida en la otra. Tope como fracción del semiancho.
constexpr float kThalwegShiftGain = 1.0f;
constexpr float kThalwegShiftMax = 0.6f;
// Forma de cada lado de la sección, cota = calado · r^p: la orilla que
// retrocede y los tramos rectos son de cajón (talud escarpado, p alto); el
// lado de la barra de punta se tiende (p bajo) y remata a cota de barra, de
// modo que en aguas medias asoma una playa ancha en el interior de la curva
// y apenas un talud en el exterior.
constexpr float kBankExponent = 4.0f;
constexpr float kBarExponent = 1.5f;
// El talud de la orilla que retrocede (y el de un tramo recto) es la llanura
// vieja cortada, con su bosque: desde esta fracción del semiancho la celda
// conserva su edad. Solo el lecho y la barra son superficie nueva.
constexpr float kBankFaceR = 0.85f;
constexpr float kBarSideMinBend = 0.25f;

std::uint32_t hash_u32(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float unit_random(std::uint32_t seed, std::uint32_t k, std::uint32_t salt) {
    const std::uint32_t h = hash_u32(seed ^ hash_u32(k * 0x9e3779b9u + salt));
    return static_cast<float>(h >> 8) / static_cast<float>(1u << 24);
}

// Transformada de distancia euclídea al cuadrado en 1D (Felzenszwalb y
// Huttenlocher 2012) sobre `f` con paso `stride`.
void edt_1d(float* f, int n, std::size_t stride, std::vector<float>& d, std::vector<int>& v,
            std::vector<float>& zz) {
    // Envolvente inferior de las parábolas de las muestras finitas.
    const auto start = [&](int q, int& k) {
        k = 0;
        v[0] = q;
        zz[0] = -kInf;
        zz[1] = kInf;
    };
    int k = -1;
    for (int q = 0; q < n; ++q) {
        const float fq = f[static_cast<std::size_t>(q) * stride];
        if (fq >= kInf) {
            continue;
        }
        if (k < 0) {
            start(q, k);
            continue;
        }
        while (true) {
            const int r = v[static_cast<std::size_t>(k)];
            const float fr = f[static_cast<std::size_t>(r) * stride];
            const float s = ((fq + static_cast<float>(q * q)) - (fr + static_cast<float>(r * r)))
                          / static_cast<float>(2 * q - 2 * r);
            if (s <= zz[static_cast<std::size_t>(k)]) {
                if (k == 0) {
                    start(q, k);
                    break;
                }
                --k;
                continue;
            }
            ++k;
            v[static_cast<std::size_t>(k)] = q;
            zz[static_cast<std::size_t>(k)] = s;
            zz[static_cast<std::size_t>(k) + 1] = kInf;
            break;
        }
    }
    if (k < 0) {
        return; // fila sin fuentes
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (zz[static_cast<std::size_t>(k) + 1] < static_cast<float>(q)) {
            ++k;
        }
        const int r = v[static_cast<std::size_t>(k)];
        const float dq = static_cast<float>(q - r);
        d[static_cast<std::size_t>(q)] = dq * dq + f[static_cast<std::size_t>(r) * stride];
    }
    for (int q = 0; q < n; ++q) {
        f[static_cast<std::size_t>(q) * stride] = d[static_cast<std::size_t>(q)];
    }
}

// Distancia (en celdas) a las celdas con f = 0; f = kInf en el resto.
void edt_2d(std::vector<float>& f, int res) {
    std::vector<int> rows(static_cast<std::size_t>(res));
    std::iota(rows.begin(), rows.end(), 0);
    const auto pass = [&](bool by_rows) {
        std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int r) {
            std::vector<float> d(static_cast<std::size_t>(res));
            std::vector<int> v(static_cast<std::size_t>(res));
            std::vector<float> zz(static_cast<std::size_t>(res) + 1);
            float* base = by_rows ? f.data() + static_cast<std::size_t>(r) * res : f.data() + r;
            edt_1d(base, res, by_rows ? 1 : static_cast<std::size_t>(res), d, v, zz);
        });
    };
    pass(true);
    pass(false);
    for (float& x : f) {
        x = x >= kInf ? kInf : std::sqrt(x);
    }
}

class Recorder {
public:
    Recorder(const Grid& grid, std::vector<float> z0, const Valley& valley, const Params& p,
             float width_m)
        : grid_(grid), valley_(valley), p_(p), half_w_(0.5f * width_m), z_(std::move(z0)) {
        const std::size_t n = z_.size();
        born_.assign(n, -1.0f);
        chan_rec_.assign(n, -1);
        last_d_.assign(n, 0.0f);
        touch_rec_.assign(n, -1);
        touch_d_.assign(n, kInf);
        touch_s_.assign(n, 0.0f);
        touch_right_.assign(n, 0.0f);
        touch_shift_.assign(n, 0.0f);
        coarse_ = std::max(1, static_cast<int>(std::lround(kCoarseCellM / grid.cell_m)));
        coarse_res_ = (grid.res - 1) / coarse_ + 1;
    }

    [[nodiscard]] glm::vec2 center(std::size_t i) const {
        const auto res = static_cast<std::size_t>(grid_.res);
        return grid_.origin + grid_.cell_m * glm::vec2{static_cast<float>(i % res),
                                                       static_cast<float>(i / res)};
    }

    // Cota bilineal; fuera de la rejilla, la de cauce lleno del valle.
    [[nodiscard]] float height_at(glm::vec2 p) const {
        const glm::vec2 g = (p - grid_.origin) / grid_.cell_m;
        const float last = static_cast<float>(grid_.res - 1);
        if (g.x < 0.0f || g.y < 0.0f || g.x > last || g.y > last) {
            return valley_.bankfull(p);
        }
        const int x0 = std::min(static_cast<int>(g.x), grid_.res - 2);
        const int z0 = std::min(static_cast<int>(g.y), grid_.res - 2);
        const float tx = g.x - static_cast<float>(x0);
        const float tz = g.y - static_cast<float>(z0);
        const auto at = [&](int x, int z) {
            return z_[static_cast<std::size_t>(z) * static_cast<std::size_t>(grid_.res)
                      + static_cast<std::size_t>(x)];
        };
        return std::lerp(std::lerp(at(x0, z0), at(x0 + 1, z0), tx),
                         std::lerp(at(x0, z0 + 1), at(x0 + 1, z0 + 1), tx), tz);
    }

    // La orilla retrocede a la inversa de su altura sobre el lecho: el mismo
    // caudal sólido que se lleva una orilla de llanura tiene que vaciar una
    // terraza varias veces más alta (Hickin y Nanson 1984).
    [[nodiscard]] float bank_erodibility(glm::vec2 node, glm::vec2 outward) const {
        const glm::vec2 probe = node + outward * (kBankProbeWidths * 2.0f * half_w_);
        const float bed = valley_.bankfull(probe) - p_.thalweg_depth_m;
        const float ref = p_.flood_stage_m + p_.thalweg_depth_m;
        return ref / std::max(height_at(probe) - bed, ref);
    }

    void record(const std::vector<glm::vec2>& axis, const std::vector<float>& rate, int k, float t);
    void overbank(float dt_yr);

    Result finish(std::vector<meander::Cutoff> oxbows, std::vector<glm::vec2> axis, float t) {
        Result r;
        r.z = std::move(z_);
        r.born_yr = std::move(born_);
        r.oxbows = std::move(oxbows);
        r.axis = std::move(axis);
        r.end_yr = t;
        r.channel_cells = prev_channel_.size();
        return r;
    }

private:
    void rasterize(const std::vector<glm::vec2>& axis, const std::vector<float>& s,
                   const std::vector<float>& shift, int k);

    Grid grid_;
    Valley valley_;
    Params p_;
    float half_w_;
    std::vector<float> z_;
    std::vector<float> born_;
    std::vector<int> chan_rec_;
    std::vector<float> last_d_;
    std::vector<int> touch_rec_;
    std::vector<float> touch_d_;
    std::vector<float> touch_s_;
    std::vector<float> touch_right_;   // desvío con signo (m, positivo a la derecha)
    std::vector<float> touch_shift_;   // tasa adimensional de migración en el punto más cercano
    std::vector<std::size_t> touched_;
    std::vector<std::size_t> prev_channel_;
    int coarse_ = 1;
    int coarse_res_ = 1;
    int current_rec_ = -1;
};

void Recorder::rasterize(const std::vector<glm::vec2>& axis, const std::vector<float>& s,
                         const std::vector<float>& shift, int k) {
    const float reach = half_w_ + kBandWidths * 2.0f * half_w_;
    const int last = grid_.res - 1;
    touched_.clear();
    for (std::size_t a = 0; a + 1 < axis.size(); ++a) {
        const glm::vec2 pa = axis[a];
        const glm::vec2 ab = axis[a + 1] - pa;
        const glm::vec2 lo = (glm::min(pa, axis[a + 1]) - reach - grid_.origin) / grid_.cell_m;
        const glm::vec2 hi = (glm::max(pa, axis[a + 1]) + reach - grid_.origin) / grid_.cell_m;
        const int x0 = std::max(static_cast<int>(std::ceil(lo.x)), 0);
        const int x1 = std::min(static_cast<int>(std::floor(hi.x)), last);
        const int z0 = std::max(static_cast<int>(std::ceil(lo.y)), 0);
        const int z1 = std::min(static_cast<int>(std::floor(hi.y)), last);
        const float len2 = std::max(glm::dot(ab, ab), 1e-6f);
        const float seg = std::sqrt(len2);
        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                const std::size_t i = static_cast<std::size_t>(z) * static_cast<std::size_t>(grid_.res)
                                    + static_cast<std::size_t>(x);
                const glm::vec2 c = center(i);
                const float t = std::clamp(glm::dot(c - pa, ab) / len2, 0.0f, 1.0f);
                const float d = glm::length(c - (pa + t * ab));
                if (d > reach) {
                    continue;
                }
                if (touch_rec_[i] != k) {
                    touch_rec_[i] = k;
                    touched_.push_back(i);
                } else if (d >= touch_d_[i]) {
                    continue;
                }
                touch_d_[i] = d;
                touch_s_[i] = s[a] + t * seg;
                const glm::vec2 off = c - (pa + t * ab);
                touch_right_[i] = (off.x * ab.y - off.y * ab.x) / seg;
                touch_shift_[i] = std::lerp(shift[a], shift[a + 1], t);
            }
        }
    }
}

void Recorder::record(const std::vector<glm::vec2>& axis, const std::vector<float>& rate, int k,
                      float t) {
    std::vector<float> s(axis.size(), 0.0f);
    for (std::size_t i = 1; i < axis.size(); ++i) {
        s[i] = s[i - 1] + glm::length(axis[i] - axis[i - 1]);
    }
    // Lecho del cauce activo monótono a lo largo de SU recorrido: la caída del
    // valle repartida en la longitud actual del cauce (más sinuoso, menos
    // pendiente).
    const float top = valley_.bankfull(axis.front()) - p_.trench_depth_m;
    const float drop = valley_.bankfull(axis.front()) - valley_.bankfull(axis.back());
    const float bed_slope = s.back() > 0.0f ? drop / s.back() : 0.0f;
    // Tasa de migración suavizada (lleva el ruido del remuestreo del eje).
    std::vector<float> shift = rate;
    for (int pass = 0; pass < 4; ++pass) {
        const std::vector<float> prev = shift;
        for (std::size_t i = 1; i + 1 < prev.size(); ++i) {
            shift[i] = 0.25f * prev[i - 1] + 0.5f * prev[i] + 0.25f * prev[i + 1];
        }
    }
    rasterize(axis, s, shift, k);

    std::vector<std::size_t> channel;
    for (const std::size_t i : touched_) {
        const float d = touch_d_[i];
        if (d > half_w_) {
            continue;
        }
        // Sección con el thalweg desplazado a la orilla exterior de la curva.
        const float n = std::clamp(touch_right_[i] / half_w_, -1.0f, 1.0f);
        const float n0 = std::clamp(kThalwegShiftGain * touch_shift_[i], -kThalwegShiftMax,
                                    kThalwegShiftMax);
        const float r = n < n0 ? (n0 - n) / (n0 + 1.0f) : (n - n0) / (1.0f - n0);
        const float bend = std::abs(n0) / kThalwegShiftMax;
        const bool bar_side = n0 != 0.0f && (n < n0) == (n0 > 0.0f);
        const float exponent = bar_side ? std::lerp(kBankExponent, kBarExponent, bend)
                                        : kBankExponent;
        const float rise = p_.trench_depth_m - (bar_side ? bend * p_.bar_below_bankfull_m : 0.0f);
        z_[i] = top - bed_slope * touch_s_[i] + rise * std::pow(r, exponent);
        const bool bank_face = r > kBankFaceR && !(bar_side && bend >= kBarSideMinBend);
        if (!bank_face || born_[i] > t - 2.0f * p_.record_interval_yr) {
            born_[i] = t;
        }
        last_d_[i] = r * half_w_;
        chan_rec_[i] = k;
        channel.push_back(i);
    }

    // Crecida grande en este intervalo (Poisson): la barra que se forma ahora
    // lleva cresta de acreción.
    const float p_flood = 1.0f - std::exp(-p_.record_interval_yr / p_.flood_recurrence_yr);
    const bool flood = unit_random(p_.seed, static_cast<std::uint32_t>(k), 0x51u) < p_flood;
    const float ridge = flood ? p_.ridge_height_m
                                    * (0.6f + 0.8f * unit_random(p_.seed, static_cast<std::uint32_t>(k), 0xa7u))
                              : 0.0f;
    for (const std::size_t i : prev_channel_) {
        if (chan_rec_[i] == k) {
            continue;
        }
        const float bankfull = valley_.bankfull(center(i));
        if (touch_rec_[i] == k) {
            // Acreción lateral: barra de punta a la orilla interior.
            z_[i] = bankfull - p_.bar_below_bankfull_m + ridge;
        } else {
            // Abandono por corta: queda el lecho hondo del eje.
            const float r = std::min(last_d_[i] / half_w_, 1.0f);
            z_[i] = std::min(z_[i], bankfull - p_.thalweg_depth_m * (1.0f - r * r));
        }
        born_[i] = t;
    }
    prev_channel_ = std::move(channel);
    current_rec_ = k;
}

void Recorder::overbank(float dt_yr) {
    const int cr = coarse_res_;
    std::vector<float> dist(static_cast<std::size_t>(cr) * static_cast<std::size_t>(cr), kInf);
    const auto res = static_cast<std::size_t>(grid_.res);
    for (const std::size_t i : prev_channel_) {
        const auto cx = static_cast<std::size_t>(static_cast<int>(i % res) / coarse_);
        const auto cz = static_cast<std::size_t>(static_cast<int>(i / res) / coarse_);
        dist[cz * static_cast<std::size_t>(cr) + cx] = 0.0f;
    }
    edt_2d(dist, cr);
    const float coarse_m = grid_.cell_m * static_cast<float>(coarse_);
    std::vector<int> rows(res);
    std::iota(rows.begin(), rows.end(), 0);
    const int now = current_rec_;
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        const auto cz = static_cast<std::size_t>(z / coarse_);
        for (std::size_t x = 0; x < res; ++x) {
            const std::size_t i = static_cast<std::size_t>(z) * res + x;
            if (chan_rec_[i] == now) {
                continue;
            }
            const float dc = dist[cz * static_cast<std::size_t>(cr)
                                  + static_cast<std::size_t>(static_cast<int>(x) / coarse_)];
            if (dc >= kInf) {
                continue;
            }
            const float d = std::max(dc * coarse_m - half_w_, 0.0f);
            const float stage = valley_.bankfull(center(i)) + p_.flood_stage_m;
            if (z_[i] >= stage) {
                continue;
            }
            const float k = p_.overbank_rate_per_yr
                          * std::max(std::exp(-d / p_.overbank_length_m), p_.overbank_far_fraction);
            z_[i] = stage - (stage - z_[i]) * std::exp(-k * dt_yr);
        }
    });
}

} // namespace

Result simulate(const Grid& grid, std::vector<float> z0, const Valley& valley, const Params& p,
                meander::Channel channel, const meander::Params& mp,
                const Heterogeneity& heterogeneity, const meander::BankDisturbance& disturbance) {
    Recorder rec(grid, std::move(z0), valley, p, mp.width_m);
    const meander::BankErodibility erodibility = [&](glm::vec2 node, glm::vec2 outward) {
        const float h = heterogeneity ? heterogeneity(node) : 1.0f;
        return h * rec.bank_erodibility(node, outward);
    };
    const int spinup_steps = static_cast<int>(std::lround(p.spinup_yr / mp.dt_yr));
    for (int k = 0; k < spinup_steps; ++k) {
        static_cast<void>(meander::step(channel, mp, erodibility, disturbance));
    }
    std::vector<meander::Cutoff> oxbows;
    const int steps = static_cast<int>(std::lround(p.duration_yr / mp.dt_yr));
    const int record_every = std::max(1, static_cast<int>(std::lround(p.record_interval_yr / mp.dt_yr)));
    const int overbank_every =
        std::max(1, static_cast<int>(std::lround(p.overbank_interval_yr / mp.dt_yr)));
    const float t0 = channel.time_yr;
    rec.record(channel.axis, meander::migration_rate(channel.axis, mp), 0, 0.0f);
    for (int k = 1; k <= steps; ++k) {
        for (meander::Cutoff& c : meander::step(channel, mp, erodibility, disturbance)) {
            c.time_yr -= t0;
            oxbows.push_back(std::move(c));
        }
        const float t = channel.time_yr - t0;
        if (k % record_every == 0) {
            rec.record(channel.axis, meander::migration_rate(channel.axis, mp), k / record_every, t);
        }
        if (k % overbank_every == 0) {
            rec.overbank(static_cast<float>(overbank_every) * mp.dt_yr);
        }
    }
    return rec.finish(std::move(oxbows), std::move(channel.axis), channel.time_yr - t0);
}

} // namespace terrain::floodplain
