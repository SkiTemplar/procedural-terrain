#include "terrain/impacts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <execution>
#include <numeric>

namespace terrain::impacts {

namespace {

// Pike (1977), cráteres simples lunares: profundidad borde-suelo 0.196·D y
// cresta 0.036·D sobre el terreno previo.
constexpr float kSimpleDepthRatio = 0.196f;
constexpr float kSimpleRimRatio = 0.036f;
// Pike (1977), cráteres complejos (D en km, resultado en km).
constexpr float kComplexDepthCoef = 1.044f;
constexpr float kComplexDepthExp = 0.301f;
constexpr float kComplexRimCoef = 0.236f;
constexpr float kComplexRimExp = 0.399f;
constexpr float kComplexFloorCoef = 0.187f;
constexpr float kComplexFloorExp = 0.249f;
// Redondeo de la cresta, en fracción de su altura: la cresta de un cráter
// fresco tiene una anchura finita (brecha de borde), no es una arista.
constexpr float kRimRounding = 0.3f;
// Exponente de la herencia del relieve previo dentro del cuenco: el fondo se
// oblitera y solo la franja del borde conserva lo que había.
constexpr int kInheritanceExp = 6;
// Mínimo de celdas para ajustar el plano regional.
constexpr int kMinFitCells = 6;
// Extensión del manto de eyecta continuo, en radios (Moore et al. 1974).
constexpr float kContinuousEjectaRadii = 2.0f;
// Pendiente máxima de la pared de un cráter fresco: reposo del derrubio
// lunar (~33°; las paredes superiores medidas van de 30 a 35°).
constexpr float kWallMaxTan = 0.65f;

// Cronología lunar (Neukum 1983, Neukum et al. 2001):
// N(≥1 km) = a·(e^{b·T} − 1) + c·T por km², T en Ga.
constexpr double kNeukumA = 5.44e-14;
constexpr double kNeukumB = 6.93;
constexpr double kNeukumC = 8.38e-4;

constexpr double kMyrPerGa = 1000.0;
constexpr double kM2PerKm2 = 1.0e6;

float smoothstep01(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Mínimo suave polinómico (Quílez): redondea la unión de dos ramas en una
// franja de anchura k sin mover nada fuera de ella.
float smooth_min(float a, float b, float k) {
    if (k <= 0.0f) {
        return std::min(a, b);
    }
    const float h = std::max(k - std::abs(a - b), 0.0f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}

// Generador SplitMix64: determinista e idéntico en cualquier plataforma (las
// distribuciones de <random> dependen de la biblioteca estándar).
class Rng {
public:
    explicit Rng(std::uint64_t seed) : state_(seed) {}

    std::uint64_t next() {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }

    // Uniforme en [0, 1) con 53 bits.
    double uniform() { return static_cast<double>(next() >> 11) * 0x1.0p-53; }

    double gaussian() {
        const double u1 = std::max(uniform(), 1e-300);
        const double u2 = uniform();
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
    }

    // Poisson: producto de uniformes para medias pequeñas, normal para grandes.
    std::uint64_t poisson(double mean) {
        if (mean <= 0.0) {
            return 0;
        }
        if (mean < 40.0) {
            const double limit = std::exp(-mean);
            std::uint64_t k = 0;
            double p = uniform();
            while (p > limit) {
                ++k;
                p *= uniform();
            }
            return k;
        }
        const double n = std::round(mean + std::sqrt(mean) * gaussian());
        return n > 0.0 ? static_cast<std::uint64_t>(n) : 0;
    }

private:
    std::uint64_t state_;
};

std::uint64_t mix_seed(std::uint64_t seed, std::int64_t stream) {
    Rng r(seed ^ (static_cast<std::uint64_t>(stream) * 0xD1B54A32D192ED03ull));
    return r.next();
}

// Plano regional h = a + b·dx + c·dz ajustado por mínimos cuadrados.
struct Plane {
    double a = 0.0;
    double b = 0.0;
    double c = 0.0;
    bool valid = false;

    float at(float dx, float dz) const {
        return static_cast<float>(a + b * dx + c * dz);
    }
};

// Sumas de las ecuaciones normales: n, Σx, Σz, Σx², Σz², Σxz, Σh, Σhx, Σhz.
using FitSums = std::array<double, 9>;

Plane solve_plane(const FitSums& s) {
    Plane p;
    if (s[0] < kMinFitCells) {
        return p;
    }
    // Sistema 3×3 simétrico por Cramer.
    const double m00 = s[0], m01 = s[1], m02 = s[2];
    const double m11 = s[3], m12 = s[5], m22 = s[4];
    const double r0 = s[6], r1 = s[7], r2 = s[8];
    const double det = m00 * (m11 * m22 - m12 * m12) - m01 * (m01 * m22 - m12 * m02)
                     + m02 * (m01 * m12 - m11 * m02);
    p.valid = true;
    if (std::abs(det) < 1e-9 * std::max(1.0, m00 * m11 * m22)) {
        p.a = r0 / m00; // celdas alineadas: solo la media
        return p;
    }
    p.a = (r0 * (m11 * m22 - m12 * m12) - m01 * (r1 * m22 - m12 * r2)
           + m02 * (r1 * m12 - m11 * r2)) / det;
    p.b = (m00 * (r1 * m22 - m12 * r2) - r0 * (m01 * m22 - m12 * m02)
           + m02 * (m01 * r2 - r1 * m02)) / det;
    p.c = (m00 * (m11 * r2 - r1 * m12) - m01 * (m01 * r2 - r1 * m02)
           + r0 * (m01 * m12 - m11 * m02)) / det;
    return p;
}

// Ventana de celdas que toca un impacto.
struct Window {
    int x0 = 0, x1 = -1, z0 = 0, z1 = -1;
    float cx = 0.0f, cz = 0.0f; // centro en celdas (fraccionario)
    bool empty() const { return x1 < x0 || z1 < z0; }
};

Window window_of(const Surface& s, const Impact& imp) {
    Window w;
    w.cx = (imp.x_m - s.origin_m) / s.cell_m;
    w.cz = (imp.z_m - s.origin_m) / s.cell_m;
    const float reach = impact_reach_cells(imp, s.cell_m);
    w.x0 = std::max(0, static_cast<int>(std::floor(w.cx - reach)));
    w.x1 = std::min(s.res - 1, static_cast<int>(std::ceil(w.cx + reach)));
    w.z0 = std::max(0, static_cast<int>(std::floor(w.cz - reach)));
    w.z1 = std::min(s.res - 1, static_cast<int>(std::ceil(w.cz + reach)));
    return w;
}

template <typename Fn>
void for_rows(const Window& w, bool parallel, const Fn& fn) {
    std::vector<int> rows(static_cast<size_t>(w.z1 - w.z0 + 1));
    std::iota(rows.begin(), rows.end(), w.z0);
    if (parallel) {
        std::for_each(std::execution::par, rows.begin(), rows.end(), fn);
    } else {
        std::for_each(rows.begin(), rows.end(), fn);
    }
}

// Plano regional del terreno previo dentro de un radio (m) y composición
// media del material excavado. Sumas por fila y reducción en orden fijo: el
// resultado no depende del reparto entre hilos.
struct PreImpact {
    Plane plane;
    float composition = -1.0f; // < 0: el centro cae fuera del recorte
};

PreImpact measure_pre_impact(const Surface& s, const Window& w, float radius_m,
                             bool parallel) {
    const size_t rows = static_cast<size_t>(w.z1 - w.z0 + 1);
    std::vector<FitSums> sums(rows, FitSums{});
    std::vector<double> comp(rows, 0.0);
    const bool has_comp = !s.composition.empty();
    const auto fit_radius = [&](float rad) {
        const float r2max = rad * rad;
        for_rows(w, parallel, [&](int z) {
            FitSums acc{};
            double cacc = 0.0;
            const float dz = (static_cast<float>(z) - w.cz) * s.cell_m;
            for (int x = w.x0; x <= w.x1; ++x) {
                const float dx = (static_cast<float>(x) - w.cx) * s.cell_m;
                if (dx * dx + dz * dz > r2max) {
                    continue;
                }
                const size_t i = static_cast<size_t>(z) * static_cast<size_t>(s.res)
                               + static_cast<size_t>(x);
                const double h = s.height[i];
                acc[0] += 1.0;
                acc[1] += dx;
                acc[2] += dz;
                acc[3] += static_cast<double>(dx) * dx;
                acc[4] += static_cast<double>(dz) * dz;
                acc[5] += static_cast<double>(dx) * dz;
                acc[6] += h;
                acc[7] += h * dx;
                acc[8] += h * dz;
                if (has_comp) {
                    cacc += s.composition[i];
                }
            }
            sums[static_cast<size_t>(z - w.z0)] = acc;
            comp[static_cast<size_t>(z - w.z0)] = cacc;
        });
        FitSums total{};
        double ctotal = 0.0;
        for (size_t r = 0; r < rows; ++r) {
            for (size_t k = 0; k < total.size(); ++k) {
                total[k] += sums[r][k];
            }
            ctotal += comp[r];
        }
        PreImpact out;
        out.plane = solve_plane(total);
        if (has_comp && total[0] > 0.0) {
            out.composition = static_cast<float>(ctotal / total[0]);
        }
        return out;
    };
    PreImpact pre = fit_radius(radius_m);
    if (!pre.plane.valid) {
        // Cráter con el centro fuera o en el filo del recorte: el plano se
        // ajusta con lo que entra del entorno inmediato.
        pre = fit_radius(2.0f * radius_m);
    }
    return pre;
}

} // namespace

CraterShape crater_shape(float diameter_m) noexcept {
    CraterShape s;
    s.radius_m = 0.5f * diameter_m;
    if (diameter_m < kComplexTransitionM) {
        s.depth_m = kSimpleDepthRatio * diameter_m;
        s.rim_m = kSimpleRimRatio * diameter_m;
        return s;
    }
    const float d_km = diameter_m / 1000.0f;
    s.depth_m = 1000.0f * kComplexDepthCoef * std::pow(d_km, kComplexDepthExp);
    s.rim_m = 1000.0f * kComplexRimCoef * std::pow(d_km, kComplexRimExp);
    s.floor_frac =
        std::clamp(kComplexFloorCoef * std::pow(d_km, kComplexFloorExp), 0.2f, 0.7f);
    return s;
}

float crater_profile(const CraterShape& shape, float x) noexcept {
    if (x >= kEjectaReachRadii) {
        return 0.0f;
    }
    // Profundidad del suelo bajo el terreno previo: la cresta sobresale rim_m.
    const float below = shape.depth_m - shape.rim_m;
    const float wall = shape.floor_frac > 0.0f
        ? std::max(0.0f, (x - shape.floor_frac) / (1.0f - shape.floor_frac))
        : x;
    // La pared no pasa del reposo del derrubio: lo que quedaría más empinado
    // se desliza durante la modificación del cráter (segundos tras el
    // impacto), así que el cuenco se apoya en un cono de esa pendiente que
    // baja desde la cresta.
    const float cone = shape.rim_m - kWallMaxTan * shape.radius_m * (1.0f - x);
    const float bowl = std::max(-below + shape.depth_m * wall * wall, cone);
    const float xe = std::max(x, 0.5f);
    const float blanket = shape.rim_m / (xe * xe * xe);
    const float profile = smooth_min(bowl, blanket, kRimRounding * shape.rim_m);
    // El manto se apaga en el último radio del alcance (sin escalón).
    return profile * (1.0f - smoothstep01(kEjectaReachRadii - 1.0f, kEjectaReachRadii, x));
}

float inheritance(float x) noexcept {
    if (x >= 1.0f) {
        return 1.0f;
    }
    float p = 1.0f;
    for (int k = 0; k < kInheritanceExp; ++k) {
        p *= x;
    }
    return p;
}

float impact_reach_cells(const Impact& impact, float cell_m) noexcept {
    return kEjectaReachRadii * 0.5f * impact.diameter_m / cell_m;
}

void apply_impact(Surface& s, const Impact& imp, bool parallel) {
    const Window w = window_of(s, imp);
    if (w.empty() || imp.diameter_m <= 0.0f) {
        return;
    }
    const CraterShape shape = crater_shape(imp.diameter_m);
    const float radius = shape.radius_m;
    const float reach = kEjectaReachRadii * radius;
    const PreImpact pre = measure_pre_impact(s, w, radius, parallel);
    const bool track_age = !s.exposure_age.empty();
    const bool track_comp = !s.composition.empty() && pre.composition >= 0.0f;

    for_rows(w, parallel, [&](int z) {
        const float dz = (static_cast<float>(z) - w.cz) * s.cell_m;
        for (int x = w.x0; x <= w.x1; ++x) {
            const float dx = (static_cast<float>(x) - w.cx) * s.cell_m;
            const float r = std::sqrt(dx * dx + dz * dz);
            if (r >= reach) {
                continue;
            }
            const float xr = r / radius;
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(s.res)
                           + static_cast<size_t>(x);
            const float profile = crater_profile(shape, xr);
            const float old = s.height[i];
            float base = old;
            if (xr < 1.0f && pre.plane.valid) {
                // Dentro del cuenco el terreno previo se sustituye por su
                // plano regional; solo la franja del borde hereda su relieve.
                const float plane = pre.plane.at(dx, dz);
                base = plane + (old - plane) * inheritance(xr);
            }
            s.height[i] = base + profile;

            // Material en superficie: el cuenco expone roca recién excavada y
            // un manto grueso entierra el regolito maduro. Más allá del manto
            // continuo (~2 radios) la eyecta cae en rayos discontinuos que se
            // mezclan con el regolito local: la cobertura se apaga hasta el
            // alcance.
            const float fresh = xr < 1.0f
                ? 1.0f
                : std::clamp(profile / kFreshBlanketM, 0.0f, 1.0f)
                      * (1.0f - smoothstep01(kContinuousEjectaRadii, kEjectaReachRadii, xr));
            if (fresh <= 0.0f) {
                continue;
            }
            if (track_age) {
                s.exposure_age[i] += (imp.age_ga - s.exposure_age[i]) * fresh;
            }
            if (track_comp) {
                s.composition[i] += (pre.composition - s.composition[i]) * fresh;
            }
        }
    });
}

void apply_batch(Surface& s, std::span<const Impact> batch) {
    // Teselas para aplicar en paralelo los cráteres pequeños: cuatro colores
    // de teselas no vecinas; un cráter cuya ventana sea menor que media tesela
    // no alcanza otra tesela del mismo color.
    constexpr int kTileCells = 128;
    constexpr float kParallelReachCells = 48.0f;
    const float small_reach = 0.5f * static_cast<float>(kTileCells) - 1.0f;
    const int tiles = (s.res + kTileCells - 1) / kTileCells;
    std::vector<std::vector<const Impact*>> by_tile(static_cast<size_t>(tiles * tiles));
    const auto tile_of = [&](float w) {
        const float cell = std::clamp((w - s.origin_m) / s.cell_m, 0.0f,
                                      static_cast<float>(s.res - 1));
        return static_cast<int>(cell) / kTileCells;
    };
    for (const Impact& imp : batch) {
        const float reach = impact_reach_cells(imp, s.cell_m);
        if (reach >= small_reach) {
            apply_impact(s, imp, reach >= kParallelReachCells);
            continue;
        }
        by_tile[static_cast<size_t>(tile_of(imp.z_m) * tiles + tile_of(imp.x_m))]
            .push_back(&imp);
    }
    for (int color = 0; color < 4; ++color) {
        std::vector<int> group;
        for (int tz = color >> 1; tz < tiles; tz += 2) {
            for (int tx = color & 1; tx < tiles; tx += 2) {
                group.push_back(tz * tiles + tx);
            }
        }
        std::for_each(std::execution::par, group.begin(), group.end(), [&](int t) {
            for (const Impact* imp : by_tile[static_cast<size_t>(t)]) {
                apply_impact(s, *imp, false);
            }
        });
    }
}

double neukum_n1(double age_ga) noexcept {
    return kNeukumA * (std::exp(kNeukumB * age_ga) - 1.0) + kNeukumC * age_ga;
}

double neukum_age(double n1_per_km2, double max_age_ga) noexcept {
    double lo = 0.0;
    double hi = max_age_ga;
    for (int it = 0; it < 48; ++it) {
        const double mid = 0.5 * (lo + hi);
        (neukum_n1(mid) < n1_per_km2 ? lo : hi) = mid;
    }
    return 0.5 * (lo + hi);
}

double degradation_dose_m2(double age_ga, double kappa_now_m2_per_myr) noexcept {
    // ∫ κ_hoy·flujo/flujo_hoy dt = κ_hoy · N(edad) / (dN/dt hoy), con
    // dN/dt hoy = kNeukumC por Ga (el término exponencial ya es nulo).
    return kappa_now_m2_per_myr * kMyrPerGa * neukum_n1(age_ga) / kNeukumC;
}

double cumulative_density(const ProductionFunction& pf, double diameter_m) noexcept {
    const double at_knee = pf.n1_per_km2 * std::pow(pf.knee_m / 1000.0, -pf.slope_large);
    if (diameter_m >= pf.knee_m) {
        return pf.n1_per_km2 * std::pow(diameter_m / 1000.0, -pf.slope_large);
    }
    return at_knee * std::pow(diameter_m / pf.knee_m, -pf.slope_small);
}

namespace {

struct Bin {
    double lo = 0.0;
    double hi = 0.0;
    double slope = 0.0;
    std::int64_t index = 0; // flujo aleatorio propio (estable al cambiar d_min)
};

// Octavas de diámetro a partir del codo, hacia abajo y hacia arriba: ninguna
// cruza el cambio de pendiente.
std::vector<Bin> octave_bins(const HistoryParams& p) {
    std::vector<Bin> bins;
    const ProductionFunction& pf = p.production;
    double hi = pf.knee_m;
    for (std::int64_t k = -1; hi > p.min_diameter_m; --k) {
        const double lo = std::max(hi * 0.5, static_cast<double>(p.min_diameter_m));
        bins.push_back({lo, hi, pf.slope_small, k});
        hi *= 0.5;
    }
    double lo = pf.knee_m;
    for (std::int64_t k = 0; lo < p.max_diameter_m; ++k) {
        const double top = std::min(lo * 2.0, static_cast<double>(p.max_diameter_m));
        const double bottom = std::max(lo, static_cast<double>(p.min_diameter_m));
        if (bottom < top) {
            bins.push_back({bottom, top, pf.slope_large, k});
        }
        lo *= 2.0;
    }
    return bins;
}

// Edad cuya fracción acumulada del flujo de toda la historia es `fraction`.
double age_at_fraction(double fraction, double surface_age_ga) {
    return neukum_age(fraction * neukum_n1(surface_age_ga), surface_age_ga);
}

// Fracción de los impactos de diámetro D cuya huella sobrevive hasta hoy: la
// difusión borra un cráter cuando √dosis supera erase_ratio·D. La dosis es
// proporcional al flujo acumulado, así que la fracción es lineal en él.
double survival_fraction(const HistoryParams& p, double diameter_m) {
    if (p.diffusivity_m2_per_myr <= 0.0f) {
        return 1.0;
    }
    const double erase = p.erase_ratio * diameter_m;
    const double full = degradation_dose_m2(p.surface_age_ga, p.diffusivity_m2_per_myr);
    return std::min(1.0, erase * erase / full);
}

} // namespace

std::vector<Impact> sample_history(const HistoryParams& p) {
    std::vector<Impact> out;
    for (const Bin& bin : octave_bins(p)) {
        Rng rng(mix_seed(p.seed, bin.index));
        // Recorte ampliado por el alcance de la eyecta del mayor de la octava.
        const double side = p.domain_m + 2.0 * kEjectaReachRadii * 0.5 * bin.hi;
        const double per_km2 = cumulative_density(p.production, bin.lo)
                             - cumulative_density(p.production, bin.hi);
        const double expected = per_km2 * side * side / kM2PerKm2;
        // Adelgazado exacto: se muestrea con la supervivencia del mayor de la
        // octava (la más alta) y cada impacto se acepta con su razón.
        const double p_max = survival_fraction(p, bin.hi);
        const std::uint64_t count = rng.poisson(expected * p_max);
        const double lo_pow = std::pow(bin.lo, -bin.slope);
        const double hi_pow = std::pow(bin.hi, -bin.slope);
        for (std::uint64_t n = 0; n < count; ++n) {
            const double u = rng.uniform();
            const double d = std::pow(lo_pow - u * (lo_pow - hi_pow), -1.0 / bin.slope);
            const double survive = survival_fraction(p, d);
            const double accept = rng.uniform();
            const double when = rng.uniform();
            const double x = (rng.uniform() - 0.5) * side;
            const double z = (rng.uniform() - 0.5) * side;
            if (accept * p_max >= survive) {
                continue;
            }
            Impact imp;
            imp.diameter_m = static_cast<float>(d);
            imp.age_ga = static_cast<float>(age_at_fraction(when * survive, p.surface_age_ga));
            imp.x_m = static_cast<float>(x);
            imp.z_m = static_cast<float>(z);
            out.push_back(imp);
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const Impact& a, const Impact& b) { return a.age_ga > b.age_ga; });
    return out;
}

void diffuse(std::span<float> h, int res, float cell_m, float kappa_t_m2) {
    const float alpha = kappa_t_m2 / (cell_m * cell_m);
    if (alpha <= 0.0f || res < 2) {
        return;
    }
    // Coeficientes de Thomas del sistema (I − α·D²) con flujo nulo en los
    // extremos: son los mismos para todas las filas y columnas.
    const size_t n = static_cast<size_t>(res);
    std::vector<float> cp(n);
    std::vector<float> inv_m(n);
    for (size_t i = 0; i < n; ++i) {
        const bool end = (i == 0 || i == n - 1);
        const float b = 1.0f + (end ? alpha : 2.0f * alpha);
        const float m = (i == 0) ? b : b + alpha * cp[i - 1];
        inv_m[i] = 1.0f / m;
        cp[i] = -alpha * inv_m[i];
    }
    std::vector<int> lines(n);
    std::iota(lines.begin(), lines.end(), 0);
    // Filas: cada una es un sistema independiente.
    std::for_each(std::execution::par, lines.begin(), lines.end(), [&](int z) {
        float* row = h.data() + static_cast<size_t>(z) * n;
        row[0] *= inv_m[0];
        for (size_t i = 1; i < n; ++i) {
            row[i] = (row[i] + alpha * row[i - 1]) * inv_m[i];
        }
        for (size_t i = n - 1; i-- > 0;) {
            row[i] -= cp[i] * row[i + 1];
        }
    });
    // Columnas: barrido por filas enteras sobre bloques de columnas contiguas
    // (acceso secuencial en memoria, cada columna independiente).
    constexpr size_t kBlock = 256;
    std::vector<int> blocks((n + kBlock - 1) / kBlock);
    std::iota(blocks.begin(), blocks.end(), 0);
    std::for_each(std::execution::par, blocks.begin(), blocks.end(), [&](int b) {
        const size_t x0 = static_cast<size_t>(b) * kBlock;
        const size_t x1 = std::min(n, x0 + kBlock);
        for (size_t x = x0; x < x1; ++x) {
            h[x] *= inv_m[0];
        }
        for (size_t z = 1; z < n; ++z) {
            float* row = h.data() + z * n;
            const float* prev = row - n;
            for (size_t x = x0; x < x1; ++x) {
                row[x] = (row[x] + alpha * prev[x]) * inv_m[z];
            }
        }
        for (size_t z = n - 1; z-- > 0;) {
            float* row = h.data() + z * n;
            const float* next = row + n;
            for (size_t x = x0; x < x1; ++x) {
                row[x] -= cp[z] * next[x];
            }
        }
    });
}

std::size_t flood_lava(Surface& s, float level, float age_ga) {
    const size_t n = static_cast<size_t>(s.res);
    std::vector<std::uint8_t> seen(n * n, 0);
    std::vector<size_t> stack;
    const auto push = [&](size_t i) {
        if (!seen[i] && s.height[i] < level) {
            seen[i] = 1;
            stack.push_back(i);
        }
    };
    for (size_t k = 0; k < n; ++k) {
        push(k);
        push((n - 1) * n + k);
        push(k * n);
        push(k * n + n - 1);
    }
    push(static_cast<size_t>(
        std::min_element(s.height.begin(), s.height.end()) - s.height.begin()));
    std::size_t flooded = 0;
    while (!stack.empty()) {
        const size_t i = stack.back();
        stack.pop_back();
        s.height[i] = level;
        if (!s.composition.empty()) {
            s.composition[i] = 1.0f;
        }
        if (!s.exposure_age.empty()) {
            s.exposure_age[i] = age_ga;
        }
        ++flooded;
        const size_t x = i % n;
        const size_t z = i / n;
        if (x > 0) push(i - 1);
        if (x + 1 < n) push(i + 1);
        if (z > 0) push(i - n);
        if (z + 1 < n) push(i + n);
    }
    return flooded;
}

} // namespace terrain::impacts
