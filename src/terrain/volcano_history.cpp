#include "terrain/volcano_history.h"

#include "terrain/lem.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <execution>
#include <numeric>
#include <vector>

namespace terrain {

namespace {

using volcanic::Edifice;

// ---- Cronología ----
constexpr float kHistoryYr = 60000.0f;
// Los últimos milenios (lo que se ve fresco) se simulan en el grid fino:
// primero un reposo erosivo que talla los barrancos a esa escala y después
// las erupciones recientes.
constexpr float kReposeYr = 6000.0f;
constexpr float kRecentYr = 2400.0f;
constexpr float kOldEndYr = kHistoryYr - kReposeYr - kRecentYr;
constexpr float kEpochYr = 3000.0f;           // erosión entre erupciones antiguas
constexpr float kRecentEpochYr = 400.0f;      // y entre las recientes
constexpr float kSubstrateBornYr = -400000.0f;
constexpr float kSubstrateErosionYr = 40000.0f;

// ---- Resolución ----
constexpr float kOldCellM = 125.0f;
constexpr float kRecentCellM = 20.0f;

// ---- Sustrato: llanura con pendiente regional y ondulación suave ----
constexpr float kRegionalSlope = 0.012f;
constexpr float kSubstrateReliefM = 50.0f;
constexpr float kRoughnessM = 2.0f;

// ---- Presupuesto eruptivo ----
// Volumen total emitido ∝ H³ (edificio autosemejante): con este coeficiente
// la cumbre ronda la altura objetivo del preset (mountain_height_m).
constexpr double kVolumeCoef = 5.5;
constexpr float kLavaShare = 0.58f;
constexpr float kExplosiveShare = 0.32f;  // el resto, erupciones de flanco
constexpr double kLavaMeanM3 = 7.0e7;
constexpr double kExplosionMeanM3 = 4.0e7;
constexpr double kConeMeanM3 = 8.0e6;
constexpr double kFlankLavaMeanM3 = 3.0e7;
constexpr float kLavaDaysMean = 30.0f;    // duración típica de una emisión
constexpr float kVentRadiusM = 40.0f;

// ---- Geometría de bocas ----
constexpr float kSummitOffsetM = 700.0f;  // la boca central cerca del centro
constexpr float kAncestralOffsetM = 2300.0f;
constexpr float kAncestralShare = 0.35f;  // fracción de la historia antigua
constexpr float kVentWanderM = 90.0f;
constexpr float kBreachMinM = 150.0f;  // boca efusiva bajo la cumbre
constexpr float kBreachMaxM = 450.0f;
constexpr float kFlankMinM = 1300.0f;
constexpr float kFlankMaxM = 4200.0f;
constexpr float kRiftShare = 0.7f;        // fisuras alineadas con el rift
constexpr float kRiftSpreadRad = 0.35f;

// ---- Piroclastos y cráteres ----
constexpr float kReposeTan = 0.65f;  // ~33°: escoria y ceniza sueltas
constexpr float kWallTan = 1.0f;     // pared recién excavada: falla por encima de 45°
constexpr float kCraterRadiusCoef = 0.55f;  // r_c = coef·V^(1/3)
// Erupción de cumbre vulcaniana/subpliniana: balísticos y caída proximal
// gruesa cerca de la boca (lo que, relajado a reposo, levanta el cono alto)
// y una pluma cuyo depósito decae en km y en parte sale del dominio. La
// longitud de decaimiento crece con la columna eruptiva, ~V^(1/3) (Pyle 1989).
constexpr float kSummitBallisticFrac = 0.3f;
constexpr float kPlumeDecayRefM = 700.0f;  // a 10⁷ m³
constexpr float kPlumeElongation = 2.5f;
// Cono de escoria estromboliano: casi todo balístico y a decenas de metros.
constexpr float kConeBallisticFrac = 0.85f;
constexpr float kConePlumeDecayM = 400.0f;
constexpr double kParoxysmM3 = 6.0e7;
constexpr float kPitRadiusM = 380.0f;
constexpr float kPitDepthM = 420.0f;
constexpr float kPitElongation = 0.14f;  // cráter alargado según el rift
constexpr float kPitLobes = 0.06f;
constexpr float kRimFissureMin = 2.0f;  // fisura del flanco alto (× radio del cráter)
constexpr float kRimFissureMax = 2.5f;

constexpr float kPi = 3.14159265f;

// SplitMix64: secuencia determinista por seed, igual en todo compilador (las
// distribuciones de la STL no lo son).
class Rng {
public:
    explicit Rng(std::uint64_t seed) : state_(seed) {}
    std::uint64_t next() {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float uniform() { return static_cast<float>(next() >> 40) * (1.0f / 16777216.0f); }
    float range(float a, float b) { return a + (b - a) * uniform(); }
    float normal() {
        const float u1 = std::max(uniform(), 1e-7f);
        const float u2 = uniform();
        return std::sqrt(-2.0f * std::log(u1)) * std::cos(2.0f * kPi * u2);
    }
    // Lognormal de media `mean` y dispersión logarítmica `sigma`.
    double lognormal(double mean, float sigma) {
        return mean * std::exp(static_cast<double>(sigma * normal() - 0.5f * sigma * sigma));
    }

private:
    std::uint64_t state_;
};

enum class EventKind : std::uint8_t { SummitLava, Explosion, Flank, Paroxysm };

struct Event {
    float time_yr = 0.0f;
    EventKind kind = EventKind::SummitLava;
    glm::vec2 vent_m{0.0f};  // mundo
    double volume_m3 = 0.0;  // lava o piroclasto juvenil
    double cone_m3 = 0.0;    // cono de escoria de una erupción de flanco
    float duration_days = kLavaDaysMean;
    volcanic::PitShape pit;  // falla anular del colapso (paroxismo)
};

// Geometría común de los grids de trabajo: todos cubren el mismo dominio
// simulado y comparten la esquina de origen.
struct Frame {
    float origin_m = 0.0f;  // coordenada de mundo de la celda (0, 0)
    float span_m = 0.0f;    // lado del dominio simulado
    int sim_res = 0;
    float sim_cell = 0.0f;
    int margin = 0;
};

Edifice make_grid(const Frame& fr, float target_cell, float born_yr) {
    const int factor = std::max(1, static_cast<int>(std::lround(target_cell / fr.sim_cell)));
    if (factor == 1) {
        return Edifice(fr.sim_res, fr.sim_cell, born_yr);
    }
    const int res = static_cast<int>(std::ceil(static_cast<float>(fr.sim_res - 1)
                                               / static_cast<float>(factor)))
                  + 1;
    return Edifice(res, fr.sim_cell * static_cast<float>(factor), born_yr);
}

glm::vec2 to_cells(const Edifice& ed, const Frame& fr, glm::vec2 world_m) {
    return (world_m - glm::vec2{fr.origin_m}) / ed.cell_m;
}

float bilinear(const std::vector<float>& g, int res, float fx, float fz) {
    fx = std::clamp(fx, 0.0f, static_cast<float>(res - 1));
    fz = std::clamp(fz, 0.0f, static_cast<float>(res - 1));
    const int x0 = std::min(static_cast<int>(fx), res - 2);
    const int z0 = std::min(static_cast<int>(fz), res - 2);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    const auto at = [&](int x, int z) {
        return g[static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                 + static_cast<std::size_t>(x)];
    };
    return std::lerp(std::lerp(at(x0, z0), at(x0 + 1, z0), tx),
                     std::lerp(at(x0, z0 + 1), at(x0 + 1, z0 + 1), tx), tz);
}

// Pasa el edificio (y el aluvión) a otro grid del mismo dominio: cota
// bicúbica y campos continuos bilineales. La edad se interpola en escala
// logarítmica: en el interior de cada superficie conserva su fecha y el
// contacto entre dos coladas queda en una curva suave, no en la escalera de
// las celdas gruesas.
void resample(const Edifice& src, Edifice& dst, volcanic::ErosionFields& fields) {
    const float k = dst.cell_m / src.cell_m;
    const float latest = *std::max_element(src.born_yr.begin(), src.born_yr.end()) + 1.0f;
    std::vector<float> log_age(src.born_yr.size());
    for (std::size_t i = 0; i < log_age.size(); ++i) {
        log_age[i] = std::log(latest - src.born_yr[i]);
    }
    std::vector<float> alluvium(dst.ground.size(), 0.0f);
    std::vector<int> rows(static_cast<std::size_t>(dst.res));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < dst.res; ++x) {
            const float fx = static_cast<float>(x) * k;
            const float fz = static_cast<float>(z) * k;
            const std::size_t i = dst.idx(x, z);
            dst.ground[i] = sample_bicubic(src.ground, src.res, fx, fz);
            dst.loose_m[i] = std::max(bilinear(src.loose_m, src.res, fx, fz), 0.0f);
            dst.lithology[i] = bilinear(src.lithology, src.res, fx, fz);
            dst.born_yr[i] = latest - std::exp(bilinear(log_age, src.res, fx, fz));
            if (!fields.alluvium_m.empty()) {
                alluvium[i] = bilinear(fields.alluvium_m, src.res, fx, fz);
            }
        }
    });
    fields.alluvium_m = std::move(alluvium);
    fields.rate_m_yr.clear();
}

// Rugosidad inicial (m) de la superficie que hereda la erosión, como en los
// LEM de referencia: sin ella, en un flanco liso el D8 traza cauces rectos y
// paralelos a la rejilla. Solo perturba la condición inicial.
void roughen(Edifice& ed, float amplitude_m, std::uint32_t salt) {
    for (std::size_t i = 0; i < ed.ground.size(); ++i) {
        std::uint32_t h = (static_cast<std::uint32_t>(i) ^ salt) * 0x9E3779B1u;
        h ^= h >> 16;
        h *= 0x85EBCA6Bu;
        h ^= h >> 13;
        ed.ground[i] += amplitude_m * (static_cast<float>(h >> 8) / 16777216.0f - 0.5f);
    }
}

// Sustrato previo: llanura con pendiente regional suave y ondulación de
// gran longitud de onda (el ruido solo perturba la condición inicial),
// disecada después por la misma erosión que el edificio.
void build_substrate(Edifice& ed, const Frame& fr, const PriorsContext& ctx,
                     volcanic::ErosionFields& fields) {
    const float theta = ctx.noise.fbm(glm::vec3{-23.4f, 0.0f, 61.7f}, 1) * 2.0f * kPi;
    const glm::vec2 downhill{std::cos(theta), std::sin(theta)};
    for (int z = 0; z < ed.res; ++z) {
        for (int x = 0; x < ed.res; ++x) {
            const glm::vec2 w = glm::vec2{fr.origin_m}
                              + glm::vec2{static_cast<float>(x), static_cast<float>(z)}
                                    * ed.cell_m;
            const glm::vec3 p_km{w.x / 1000.0f, 0.0f, w.y / 1000.0f};
            const float undulation =
                ctx.noise.fbm(p_km * 0.22f + glm::vec3{31.9f, 0.0f, -12.6f}, 3);
            ed.ground[ed.idx(x, z)] = kRegionalSlope * (0.5f * fr.span_m - glm::dot(w, downhill))
                                    + kSubstrateReliefM * (undulation + 1.0f);
        }
    }
    // El punto más bajo del dominio simulado queda en el nivel de base.
    const float low = *std::min_element(ed.ground.begin(), ed.ground.end());
    for (float& g : ed.ground) {
        g -= low;
    }
    roughen(ed, kRoughnessM, 0x68E31DA4u);
    volcanic::ErosionParams p;
    p.max_step_yr = 2000.0f;
    volcanic::erode_edifice(ed, kSubstrateErosionYr, 0.0f, p, fields);
}

glm::vec2 random_unit(Rng& rng) {
    const float a = rng.range(0.0f, 2.0f * kPi);
    return {std::cos(a), std::sin(a)};
}

// Boca de flanco: a lo largo del rift (rumbo tectónico) en la mayoría de los
// casos, a una distancia de la boca central dentro del flanco.
glm::vec2 flank_vent(Rng& rng, glm::vec2 center, glm::vec2 rift) {
    glm::vec2 dir = random_unit(rng);
    if (rng.uniform() < kRiftShare) {
        const float base = std::atan2(rift.y, rift.x) + (rng.uniform() < 0.5f ? 0.0f : kPi);
        const float a = base + kRiftSpreadRad * rng.normal();
        dir = {std::cos(a), std::sin(a)};
    }
    return center + dir * rng.range(kFlankMinM, kFlankMaxM);
}

// Boca de una erupción de cumbre. La explosiva sale por el conducto; la
// efusiva, por la brecha del cráter o una fisura justo bajo la cumbre (la
// lava de un cono no rebosa a la vez por todo el borde: con la boca en el
// ápice se derramaba en abanico radial, se enfriaba en lámina y se apilaba
// en la cumbre).
glm::vec2 summit_vent(Rng& rng, glm::vec2 conduit, EventKind kind) {
    if (kind == EventKind::Explosion) {
        return conduit + random_unit(rng) * kVentWanderM * rng.uniform();
    }
    return conduit + random_unit(rng) * rng.range(kBreachMinM, kBreachMaxM);
}

// Erupciones antiguas: se reparten por tipo hasta agotar el presupuesto,
// con fechas uniformes ordenadas en [0, kOldEndYr].
std::vector<Event> old_history(Rng& rng, double budget_m3, glm::vec2 ancestral,
                               glm::vec2 summit, glm::vec2 rift) {
    std::vector<Event> events;
    double spent = 0.0;
    while (spent < budget_m3) {
        Event e;
        const float roll = rng.uniform();
        if (roll < kLavaShare) {
            e.kind = EventKind::SummitLava;
            e.volume_m3 = rng.lognormal(kLavaMeanM3, 0.6f);
            e.duration_days = kLavaDaysMean * std::exp(0.4f * rng.normal());
        } else if (roll < kLavaShare + kExplosiveShare) {
            e.kind = EventKind::Explosion;
            e.volume_m3 = rng.lognormal(kExplosionMeanM3, 0.7f);
        } else {
            e.kind = EventKind::Flank;
            e.volume_m3 = rng.lognormal(kFlankLavaMeanM3, 0.6f);
            e.cone_m3 = rng.lognormal(kConeMeanM3, 0.5f);
            e.duration_days = 0.5f * kLavaDaysMean * std::exp(0.4f * rng.normal());
        }
        spent += e.volume_m3 + e.cone_m3;
        events.push_back(e);
    }
    std::vector<float> times(events.size());
    for (float& t : times) {
        t = rng.range(0.0f, kOldEndYr);
    }
    std::sort(times.begin(), times.end());
    for (std::size_t k = 0; k < events.size(); ++k) {
        Event& e = events[k];
        e.time_yr = times[k];
        const glm::vec2 center = e.time_yr < kAncestralShare * kOldEndYr ? ancestral : summit;
        e.vent_m = e.kind == EventKind::Flank ? flank_vent(rng, center, rift)
                                              : summit_vent(rng, center, e.kind);
    }
    return events;
}

// Últimos milenios: lo que la superficie conserva fresco. Coladas de cumbre
// y de flanco, conos adventicios y explosiones; hace ~850 años, el
// paroxismo que vació el reservorio somero y hundió la cumbre (el cráter
// actual), y después erupciones de flanco y una fisura bajo el borde del
// cráter, que no lo rellenan: sus coladas son las lenguas negras sin
// vegetación.
std::vector<Event> recent_history(Rng& rng, glm::vec2 summit, glm::vec2 rift) {
    struct Planned {
        EventKind kind;
        float age_yr;  // antigüedad aproximada
    };
    const Planned plan[] = {{EventKind::SummitLava, 2200.0f}, {EventKind::Flank, 1900.0f},
                            {EventKind::Explosion, 1600.0f},  {EventKind::SummitLava, 1350.0f},
                            {EventKind::SummitLava, 1100.0f}, {EventKind::Paroxysm, 850.0f},
                            {EventKind::Flank, 420.0f},       {EventKind::SummitLava, 260.0f},
                            {EventKind::Flank, 140.0f}};
    std::vector<Event> events;
    bool collapsed = false;
    for (const Planned& pl : plan) {
        Event e;
        e.kind = pl.kind;
        e.time_yr = kHistoryYr - pl.age_yr * rng.range(0.9f, 1.1f);
        if (e.kind == EventKind::Paroxysm) {
            e.vent_m = summit;
            e.volume_m3 = kParoxysmM3;
            e.pit.radius_m = kPitRadiusM;
            e.pit.elongation = kPitElongation;
            e.pit.axis_rad = std::atan2(rift.y, rift.x);
            e.pit.lobes = kPitLobes;
            e.pit.lobe_phase = rng.range(0.0f, 2.0f * kPi);
            collapsed = true;
        } else if (e.kind == EventKind::Flank) {
            e.vent_m = flank_vent(rng, summit, rift);
            e.volume_m3 = rng.lognormal(1.3e7, 0.3f);
            e.cone_m3 = rng.lognormal(6.0e6, 0.4f);
            e.duration_days = 0.5f * kLavaDaysMean;
        } else if (e.kind == EventKind::SummitLava) {
            // Tras el colapso, la boca efusiva es una fisura bajo el borde.
            e.vent_m = collapsed ? summit + random_unit(rng) * kPitRadiusM
                                                * rng.range(kRimFissureMin, kRimFissureMax)
                                 : summit_vent(rng, summit, e.kind);
            e.volume_m3 = rng.lognormal(1.4e7, 0.35f);
        } else {
            e.vent_m = summit;
            e.volume_m3 = rng.lognormal(2.5e7, 0.4f);
        }
        events.push_back(e);
    }
    // La incertidumbre de la datación puede cruzar dos erupciones cercanas.
    std::stable_sort(events.begin(), events.end(),
                     [](const Event& a, const Event& b) { return a.time_yr < b.time_yr; });
    return events;
}

struct Ledger {
    double erupted = 0.0;
    double exported = 0.0;
    double subsided = 0.0;
    double built = 0.0;
    int eruptions = 0;
};

float plume_decay(double volume_m3) {
    return kPlumeDecayRefM * static_cast<float>(std::cbrt(volume_m3 / 1.0e7));
}

float rate_for(const Event& e) {
    return static_cast<float>(e.volume_m3) / (e.duration_days * 86400.0f);
}

volcanic::LavaFlowReport lava(Edifice& ed, glm::vec2 vent_cells, const Event& e) {
    volcanic::LavaEruption ev;
    ev.vent = vent_cells;
    ev.vent_radius_cells = std::max(0.5f, kVentRadiusM / ed.cell_m);
    ev.volume_m3 = e.volume_m3;
    ev.rate_m3s = rate_for(e);
    ev.time_yr = e.time_yr;
    return volcanic::erupt_lava(ed, ev);
}

// Explosión con cráter: arranca la roca del cráter y la reparte con el
// juvenil (balístico hasta el borde, pluma a sotavento); relaja a reposo.
// Devuelve el volumen que la pluma lleva fuera del dominio.
double explode(Edifice& ed, glm::vec2 vent, double juvenile_m3, float radius_m,
               float time_yr, glm::vec2 wind, float plume_decay_m, float ballistic_frac) {
    const double lithics = volcanic::excavate_crater(ed, vent, radius_m, 0.5f * radius_m, time_yr);
    volcanic::TephraEruption t;
    t.vent = vent;
    t.volume_m3 = juvenile_m3 + lithics;
    t.ballistic_frac = ballistic_frac;
    t.ballistic_range_m = std::max(radius_m, ed.cell_m);
    t.plume_decay_m = plume_decay_m;
    t.elongation = kPlumeElongation;
    t.wind_to = wind;
    t.time_yr = time_yr;
    const volcanic::TephraDeposit dep = volcanic::deposit_tephra(ed, t);
    volcanic::Window win = dep.window;
    const int r = static_cast<int>(std::ceil(radius_m / ed.cell_m)) + 2;
    const int cx = static_cast<int>(std::lround(vent.x));
    const int cz = static_cast<int>(std::lround(vent.y));
    win = {std::min(win.x0, cx - r), std::min(win.z0, cz - r), std::max(win.x1, cx + r),
           std::max(win.z1, cz + r)};
    win = {std::max(win.x0, 0), std::max(win.z0, 0), std::min(win.x1, ed.res - 1),
           std::min(win.z1, ed.res - 1)};
    volcanic::relax_slopes(ed, win, time_yr, kReposeTan, kWallTan);
    return t.volume_m3 - dep.deposited_m3;
}

// Erupción de flanco: cono de escoria estromboliano (casi todo balístico y
// cerca de la boca) y después la colada, que sale por la misma boca y lo abre.
double flank_eruption(Edifice& ed, glm::vec2 vent, const Event& e, glm::vec2 wind,
                      Ledger& led) {
    const float radius = 0.35f * static_cast<float>(std::cbrt(e.cone_m3));
    led.exported += explode(ed, vent, e.cone_m3, radius, e.time_yr, wind, kConePlumeDecayM,
                            kConeBallisticFrac);
    Event flow = e;
    flow.time_yr = e.time_yr + 0.01f;
    const auto rep = lava(ed, vent, flow);
    led.exported += rep.exported_m3;
    return e.cone_m3 + rep.emitted_m3;
}

// Paroxismo: erupción explosiva grande que vacía el reservorio somero; la
// cumbre se hunde en pistón sobre él (cráter de colapso) y sus paredes fallan.
void paroxysm(Edifice& ed, glm::vec2 vent, const Event& e, glm::vec2 wind, Ledger& led) {
    const float radius = kCraterRadiusCoef * static_cast<float>(std::cbrt(e.volume_m3));
    led.exported += explode(ed, vent, e.volume_m3, radius, e.time_yr, wind,
                            plume_decay(e.volume_m3), kSummitBallisticFrac);
    const float collapse_yr = e.time_yr + 0.02f;
    led.subsided += volcanic::collapse_pit(ed, vent, e.pit, kPitDepthM, collapse_yr);
    const int r = static_cast<int>(std::ceil(1.3f * kPitRadiusM / ed.cell_m)) + 3;
    const int cx = static_cast<int>(std::lround(vent.x));
    const int cz = static_cast<int>(std::lround(vent.y));
    volcanic::relax_slopes(ed,
                           {std::max(cx - r, 0), std::max(cz - r, 0),
                            std::min(cx + r, ed.res - 1), std::min(cz + r, ed.res - 1)},
                           collapse_yr, kReposeTan, kWallTan);
}

void apply_event(Edifice& ed, const Frame& fr, const Event& e, glm::vec2 wind, Ledger& led) {
    const double before = ed.volume_m3();
    const glm::vec2 vent = to_cells(ed, fr, e.vent_m);
    double emitted = e.volume_m3;
    if (e.kind == EventKind::SummitLava) {
        const auto rep = lava(ed, vent, e);
        emitted = rep.emitted_m3;
        led.exported += rep.exported_m3;
    } else if (e.kind == EventKind::Explosion) {
        const float radius = kCraterRadiusCoef * static_cast<float>(std::cbrt(e.volume_m3));
        led.exported += explode(ed, vent, e.volume_m3, radius, e.time_yr, wind,
                                plume_decay(e.volume_m3), kSummitBallisticFrac);
    } else if (e.kind == EventKind::Flank) {
        emitted = flank_eruption(ed, vent, e, wind, led);
    } else {
        paroxysm(ed, vent, e, wind, led);
    }
    led.erupted += emitted;
    led.built += ed.volume_m3() - before;
    ++led.eruptions;
}

// Corre las erupciones en orden con épocas de erosión intercaladas.
void run_events(Edifice& ed, const Frame& fr, const std::vector<Event>& events,
                float from_yr, float epoch_yr, glm::vec2 wind,
                volcanic::ErosionFields& fields, Ledger& led) {
    const volcanic::ErosionParams params;
    float eroded_to = from_yr;
    for (const Event& e : events) {
        while (eroded_to + epoch_yr <= e.time_yr) {
            volcanic::erode_edifice(ed, epoch_yr, eroded_to + epoch_yr, params, fields);
            eroded_to += epoch_yr;
        }
        apply_event(ed, fr, e, wind, led);
        // Lo que la erupción cubre entierra el aluvión: deja de ser suelo.
        if (fields.alluvium_m.size() == ed.ground.size()) {
            for (std::size_t i = 0; i < ed.ground.size(); ++i) {
                if (ed.born_yr[i] >= e.time_yr) {
                    fields.alluvium_m[i] = 0.0f;
                }
            }
        }
    }
}

} // namespace

VolcanoBuild build_volcano(const PriorsContext& ctx) {
    Frame fr;
    fr.margin = std::max(
        1, static_cast<int>(std::lround(ctx.margin_frac * static_cast<float>(ctx.macro_res - 1))));
    fr.sim_res = ctx.macro_res + 2 * fr.margin;
    fr.sim_cell = ctx.macro_cell;
    fr.origin_m = -0.5f * ctx.cfg.size_m - static_cast<float>(fr.margin) * ctx.macro_cell;
    fr.span_m = static_cast<float>(fr.sim_res - 1) * ctx.macro_cell;

    Rng rng(0xA5C1D2E3F4ull ^ (static_cast<std::uint64_t>(ctx.cfg.seed) * 0x9E3779B97F4A7C15ull));
    const glm::vec2 summit = random_unit(rng) * kSummitOffsetM * std::sqrt(rng.uniform());
    const glm::vec2 ancestral = summit + random_unit(rng) * kAncestralOffsetM;
    const glm::vec2 wind = glm::length(ctx.wind) > 0.5f ? ctx.wind : glm::vec2{1.0f, 0.0f};
    const double h = ctx.cfg.mountain_height_m;
    const double budget = kVolumeCoef * h * h * h;
    const std::vector<Event> old_events = old_history(rng, budget, ancestral, summit, ctx.axis);
    const std::vector<Event> recent = recent_history(rng, summit, ctx.axis);

    VolcanoBuild out;
    Ledger led;
    Edifice old = make_grid(fr, kOldCellM, kSubstrateBornYr);
    build_substrate(old, fr, ctx, out.erosion);
    run_events(old, fr, old_events, 0.0f, kEpochYr, wind, out.erosion, led);

    // Paso al grid fino: reposo erosivo y erupciones recientes.
    Edifice fine = make_grid(fr, kRecentCellM, kSubstrateBornYr);
    if (fine.res == old.res) {
        fine = old;
    } else {
        resample(old, fine, out.erosion);
    }
    roughen(fine, kRoughnessM, 0x2545F491u);
    const volcanic::ErosionParams params;
    volcanic::erode_edifice(fine, kReposeYr, kOldEndYr + kReposeYr, params, out.erosion);
    run_events(fine, fr, recent, kOldEndYr + kReposeYr, kRecentEpochYr, wind, out.erosion, led);

    if (fine.res == fr.sim_res) {
        out.edifice = std::move(fine);
    } else {
        out.edifice = Edifice(fr.sim_res, fr.sim_cell, kSubstrateBornYr);
        const std::vector<float> rate = out.erosion.rate_m_yr;
        resample(fine, out.edifice, out.erosion);
        if (!rate.empty()) {
            out.erosion.rate_m_yr.resize(out.edifice.ground.size());
            const float k = out.edifice.cell_m / fine.cell_m;
            for (int z = 0; z < out.edifice.res; ++z) {
                for (int x = 0; x < out.edifice.res; ++x) {
                    out.erosion.rate_m_yr[out.edifice.idx(x, z)] =
                        bilinear(rate, fine.res, static_cast<float>(x) * k,
                                 static_cast<float>(z) * k);
                }
            }
        }
    }
    out.present_yr = kHistoryYr;
    out.summit_vent_m = summit;
    out.erupted_m3 = led.erupted;
    out.exported_m3 = led.exported;
    out.subsided_m3 = led.subsided;
    out.built_m3 = led.built;
    out.eruptions = led.eruptions;
    return out;
}

} // namespace terrain
