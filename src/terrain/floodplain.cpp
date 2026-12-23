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
constexpr float kBankExponent = 6.0f;
constexpr float kBarExponent = 1.5f;
// Sección con la que la migración ve la altura de la orilla (Recorder::bank_).
constexpr float kDynamicBankExponent = 4.0f;
// La edad es la del último depósito: solo la barra de punta es superficie
// nueva. La orilla que retrocede (y la de un tramo recto) corta la llanura
// vieja sin cubrirla y conserva su edad, con su bosque hasta el borde. Al
// abandonar el cauce, el limo cubre el lecho pero no el talud, que empieza en
// esta fracción del semiancho.
constexpr float kBankFaceR = 0.85f;
constexpr float kBarSideMinBend = 0.25f;
// Crestas de acreción: celdas que abarca la media de crecidas a cada lado del
// cruce de la orilla, y tope de la ventana en registros. Con menos de cuatro las
// crestas quedan a medio resolver y sus huecos comunican los lagos con el cauce.
constexpr float kRidgeCells = 4.0f;
constexpr int kRidgeWindow = 12;
// Tapón de la boca de un meandro cortado: a partir de esta distancia al cauce
// nuevo (en semianchos) la barra baja hacia el lecho abandonado. La migración
// de un registro queda siempre por debajo.
constexpr float kPlugStart = 1.25f;
// Desde esta fracción del semiancho el talud desplomado se redondea.
constexpr float kLipStartR = 0.3f;

// Perfil (0 en el eje, 1 en el borde) de una orilla que ya no se socava:
// parábola con el labio redondeado, que llega a la llanura sin quiebro. El
// redondeo se queda en el borde para no restar anchura al lago.
float slumped_bank(float r) {
    if (r <= kLipStartR) {
        return r * r;
    }
    const float span = 1.0f - kLipStartR;
    const float t = (r - kLipStartR) / span;
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (2.0f * t3 - 3.0f * t2 + 1.0f) * kLipStartR * kLipStartR
         + (t3 - 2.0f * t2 + t) * span * 2.0f * kLipStartR + (3.0f * t2 - 2.0f * t3);
}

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

// Cresta de acreción que deja el registro `k`: una crecida grande en el
// intervalo (Poisson) levanta una; sin crecida, ninguna.
float flood_ridge(const Params& p, int k) {
    const auto key = static_cast<std::uint32_t>(k);
    const float p_flood = 1.0f - std::exp(-p.record_interval_yr / p.flood_recurrence_yr);
    if (unit_random(p.seed, key, 0x51u) >= p_flood) {
        return 0.0f;
    }
    return p.ridge_height_m * (0.6f + 0.8f * unit_random(p.seed, key, 0xa7u));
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
        : grid_(grid), valley_(valley), p_(p), half_w_(0.5f * width_m), z_(std::move(z0)), bank_(z_) {
        const std::size_t n = z_.size();
        born_.assign(n, -1.0f);
        chan_rec_.assign(n, -1);
        last_d_.assign(n, 0.0f);
        last_dist_.assign(n, 0.0f);
        last_rim_.assign(n, 0.0f);
        last_low_.assign(n, 0.0f);
        touch_rec_.assign(n, -1);
        touch_d_.assign(n, kInf);
        touch_s_.assign(n, 0.0f);
        touch_right_.assign(n, 0.0f);
        touch_shift_.assign(n, 0.0f);
        for (int k = 0; k <= static_cast<int>(p.duration_yr / p.record_interval_yr) + kRidgeWindow; ++k) {
            ridge_m_.push_back(flood_ridge(p, k));
        }
        coarse_ = std::max(1, static_cast<int>(std::lround(kCoarseCellM / grid.cell_m)));
        coarse_res_ = (grid.res - 1) / coarse_ + 1;
    }

    [[nodiscard]] glm::vec2 center(std::size_t i) const {
        const auto res = static_cast<std::size_t>(grid_.res);
        return grid_.origin + grid_.cell_m * glm::vec2{static_cast<float>(i % res),
                                                       static_cast<float>(i / res)};
    }

    // Cota bilineal de la orilla; fuera de la rejilla, la de cauce lleno.
    [[nodiscard]] float bank_height_at(glm::vec2 p) const {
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
            return bank_[static_cast<std::size_t>(z) * static_cast<std::size_t>(grid_.res)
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
        return ref / std::max(bank_height_at(probe) - bed, ref);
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
    // Sección del cauce activo en una celda (coordenada transversal).
    struct Section {
        float r = 0.0f;         // 0 = thalweg, 1 = orilla
        float bend = 0.0f;      // 0 = tramo recto, 1 = curva plena
        bool bar_side = false;  // lado de la barra de punta
    };

    void rasterize(const std::vector<glm::vec2>& axis, const std::vector<float>& s,
                   const std::vector<float>& shift, int k);
    [[nodiscard]] Section section_at(std::size_t i) const;
    void carve(std::size_t i, float bed, int k, float t);
    [[nodiscard]] float ridge_at(std::size_t i, int k) const;
    void leave(std::size_t i, int k, float t);
    void carve_bank(std::size_t i, const Section& c, float bed);
    void leave_bank(std::size_t i, int k);

    Grid grid_;
    Valley valley_;
    Params p_;
    float half_w_;
    std::vector<float> z_;
    // Cotas que ve la dinámica: la misma historia con una sección de cauce
    // simple. La migración es caótica (un milímetro de orilla cambia el
    // trazado siglos después), así que la forma fina de z_ no la alimenta.
    std::vector<float> bank_;
    std::vector<float> born_;
    std::vector<int> chan_rec_;
    std::vector<float> last_d_;        // distancia al thalweg en la sección (m)
    std::vector<float> last_dist_;     // distancia al eje (m)
    std::vector<float> last_rim_;      // remate de su orilla cortada sobre cauce lleno (m)
    std::vector<float> last_low_;      // ídem de la orilla construida
    std::vector<float> ridge_m_;       // cresta de la crecida de cada registro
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

// Sección con el thalweg desplazado a la orilla exterior de la curva.
Recorder::Section Recorder::section_at(std::size_t i) const {
    const float n = std::clamp(touch_right_[i] / half_w_, -1.0f, 1.0f);
    const float n0 = std::clamp(kThalwegShiftGain * touch_shift_[i], -kThalwegShiftMax,
                                kThalwegShiftMax);
    Section c;
    c.r = n < n0 ? (n0 - n) / (n0 + 1.0f) : (n - n0) / (1.0f - n0);
    c.bend = std::abs(n0) / kThalwegShiftMax;
    c.bar_side = n0 != 0.0f && (n < n0) == (n0 > 0.0f);
    return c;
}

// El cauce activo lleva su sección a una celda: rellena hasta el perfil que
// remata a cauce lleno (o a cota de barra) y corta lo que pase del que remata
// en el suelo de la llanura (la cota de crecida). Entre los dos, la orilla
// conserva su cota: el perfil llega al terreno de fuera sin escalón, y el
// contorno del agua es función de la distancia al eje, no de la rejilla.
void Recorder::carve(std::size_t i, float bed, int k, float t) {
    const Section c = section_at(i);
    const float exponent = c.bar_side ? std::lerp(kBankExponent, kBarExponent, c.bend)
                                      : kBankExponent;
    const float shape = std::pow(c.r, exponent);
    const float bar = c.bar_side ? c.bend : 0.0f;
    const float low = -bar * p_.bar_below_bankfull_m;
    const float rim = std::lerp(p_.flood_stage_m, -p_.bar_below_bankfull_m, bar);
    z_[i] = std::clamp(z_[i], bed + (p_.trench_depth_m + low) * shape,
                       bed + (p_.trench_depth_m + rim) * shape);
    if (bar >= kBarSideMinBend) {
        born_[i] = t;
    }
    carve_bank(i, c, bed);
    last_d_[i] = c.r * half_w_;
    last_dist_[i] = touch_d_[i];
    last_rim_[i] = rim;
    last_low_[i] = low;
    chan_rec_[i] = k;
}

void Recorder::carve_bank(std::size_t i, const Section& c, float bed) {
    const float exponent = c.bar_side ? std::lerp(kDynamicBankExponent, kBarExponent, c.bend)
                                      : kDynamicBankExponent;
    const float rise = p_.trench_depth_m
                     - (c.bar_side ? c.bend * p_.bar_below_bankfull_m : 0.0f);
    bank_[i] = bed + rise * std::pow(c.r, exponent);
}

void Recorder::leave_bank(std::size_t i, int k) {
    const float bankfull = valley_.bankfull(center(i));
    if (touch_rec_[i] == k) {
        bank_[i] = bankfull - p_.bar_below_bankfull_m + ridge_m_[static_cast<std::size_t>(k)];
        return;
    }
    const float r = std::min(last_d_[i] / half_w_, 1.0f);
    bank_[i] = std::min(bank_[i], bankfull - p_.thalweg_depth_m * (1.0f - r * r));
}

// Cresta de acreción de una celda que el cauce acaba de dejar al migrar: la
// de las crecidas alrededor del instante en que la orilla la cruzó. La media
// abarca lo que la orilla tarda en recorrer una celda: las crestas que la
// rejilla resuelve salen enteras y las más finas quedan en su cota media.
float Recorder::ridge_at(std::size_t i, int k) const {
    const float moved = std::max(touch_d_[i] - last_dist_[i], 1e-3f);  // m por registro
    const float cross = static_cast<float>(k) - 1.0f
                      + std::clamp((half_w_ - last_dist_[i]) / moved, 0.0f, 1.0f);
    const float half = std::clamp(kRidgeCells * grid_.cell_m / moved, 1.0f,
                                  static_cast<float>(kRidgeWindow));
    const int j0 = std::max(static_cast<int>(std::ceil(cross - half)), 0);
    const int j1 = std::min(static_cast<int>(std::floor(cross + half)),
                            static_cast<int>(ridge_m_.size()) - 1);
    float sum = 0.0f;
    float weight = 0.0f;
    for (int j = j0; j <= j1; ++j) {
        const float w = 1.0f - std::abs(static_cast<float>(j) - cross) / half;
        sum += w * ridge_m_[static_cast<std::size_t>(j)];
        weight += w;
    }
    return weight > 0.0f ? sum / weight : 0.0f;
}

// Celda que deja de ser cauce. Junto al cauce nuevo es acreción lateral
// (barra de punta en la orilla interior); lejos de él, un meandro cortado
// que conserva el lecho hondo del eje: sin corriente que la socave, la orilla
// se desploma a un talud (slumped_bank) que enlaza con la llanura. El tapón de la
// boca va de una a otro.
void Recorder::leave(std::size_t i, int k, float t) {
    const float bankfull = valley_.bankfull(center(i));
    const float r = std::min(last_d_[i] / half_w_, 1.0f);
    const float lake = bankfull
                     + std::lerp(-p_.thalweg_depth_m, last_rim_[i], slumped_bank(r));
    if (touch_rec_[i] != k) {
        z_[i] = lake;
        const bool bar_side = last_low_[i] <= -kBarSideMinBend * p_.bar_below_bankfull_m;
        if (r <= kBankFaceR || bar_side) {
            born_[i] = t;
        }
        return;
    }
    born_[i] = t;
    const float bar = bankfull - p_.bar_below_bankfull_m + ridge_at(i, k);
    const float reach = half_w_ + kBandWidths * 2.0f * half_w_;
    const float u = std::clamp((touch_d_[i] - kPlugStart * half_w_)
                                   / (reach - kPlugStart * half_w_), 0.0f, 1.0f);
    z_[i] = std::lerp(bar, lake, u * u * (3.0f - 2.0f * u));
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
        if (touch_d_[i] <= half_w_) {
            carve(i, top - bed_slope * touch_s_[i], k, t);
            channel.push_back(i);
        }
    }
    for (const std::size_t i : prev_channel_) {
        if (chan_rec_[i] != k) {
            leave(i, k, t);
            leave_bank(i, k);
        }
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
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int row) {
        const auto cz = static_cast<std::size_t>(row / coarse_);
        for (std::size_t x = 0; x < res; ++x) {
            const std::size_t i = static_cast<std::size_t>(row) * res + x;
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
            if (z_[i] >= stage && bank_[i] >= stage) {
                continue;
            }
            const float k = p_.overbank_rate_per_yr
                          * std::max(std::exp(-d / p_.overbank_length_m), p_.overbank_far_fraction);
            const float left = std::exp(-k * dt_yr);
            for (float* z : {&z_[i], &bank_[i]}) {
                if (*z < stage) {
                    *z = stage - (stage - *z) * left;
                }
            }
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
