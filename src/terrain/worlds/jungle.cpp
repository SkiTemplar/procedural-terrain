// Mundo Â«selvaÂ»: recorte de 10Ã—10 km de llanura amazÃ³nica. Un rÃ­o grande que
// entra por un borde con el caudal de su cuenca exterior migra durante miles
// de aÃ±os con un modelo de meandros por curvatura (terrain/meander.h) y su
// historia construye la llanura (terrain/floodplain.h): barras de punta con
// crestas de acreciÃ³n, meandros abandonados, diques y bajÃ­os. A un lado queda
// tierra firme: una terraza antigua de poco levantamiento que el LEM
// disecciona con sus arroyos y que el rÃ­o socava donde la alcanza.

#include "terrain/worlds/jungle.h"

#include "terrain/floodplain_streams.h"
#include "terrain/hydraulic_geometry.h"
#include "terrain/lem.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <numeric>

namespace terrain {

namespace {

// Cuenca exterior del rÃ­o (mÂ² equivalentes de la geometrÃ­a hidrÃ¡ulica): con
// la lluvia y la crecida de hydraulic_geometry.h da un cauce lleno de ~5000
// mÂ³/s y unos 300 m de anchura, un Ucayali o un MaraÃ±Ã³n medio.
constexpr float kExteriorBasinM2 = 1.6e9f;
// Pendiente del valle (Ucayali: ~10 cm/km).
constexpr float kValleySlope = 1.0e-4f;
// Cota de cauce lleno a la salida del dominio simulado sobre el nivel de base
// del recorte: deja el lecho de los meandros abandonados por encima de Ã©l.
constexpr float kBankfullAtOutletM = 15.0f;
// BajÃ­o de partida: la llanura que el cinturÃ³n de meandros aÃºn no ha
// retrabajado queda esto bajo cauce lleno.
constexpr float kBackswampDepthM = 3.0f;
// El eje se simula mÃ¡s allÃ¡ del dominio para que sus extremos fijos (que
// acumulan meandros contra un punto inmÃ³vil) queden lejos de la ventana.
constexpr float kAxisExtensionM = 10000.0f;
constexpr float kAxisSpacingM = 50.0f;
// PerturbaciÃ³n del eje inicial (fracciÃ³n de la anchura).
constexpr float kInitialWiggle = 0.05f;
// PosiciÃ³n del cauce inicial y de la terraza a travÃ©s del valle (m desde el
// centro; la terraza, del lado de la seed) y oscilaciÃ³n por seed.
constexpr float kChannelOffsetM = 900.0f;
constexpr float kTerraceEdgeM = 2300.0f;
constexpr float kFarTerraceEdgeM = 6800.0f;
constexpr float kPortJitterM = 400.0f;
constexpr float kTerraceRampM = 350.0f;
constexpr float kTerraceWarpKm = 0.9f;
// LEM de la terraza en una rejilla de como mucho este lado: su relieve de
// decenas de metros se resuelve de sobra con celdas de ~30 m.
constexpr int kTerraceLemRes = 512;
// Heterogeneidad de la orilla (Â±) y su escala; desprendimientos de orilla.
constexpr float kBankHeterogeneity = 0.25f;
constexpr float kBankHeterogeneityKm = 1.5f;
constexpr float kDisturbanceMYr = 0.75f;
// Tasa de migración por unidad de curvatura adimensional (m/año). Con W·C de
// 0,3-0,5 da 5-15 m/año en el vértice de la curva, lo medido en el Ucayali y
// el Mamoré (0,02-0,05 anchuras al año; Constantine et al. 2014). Con una
// tasa mayor el cauce retrabaja la llanura entera varias veces en la historia
// simulada y no queda más que una maraña de cauces recién abandonados.
constexpr float kMigrationMYr = 6.0f;
constexpr float kMeanderDtYr = 2.0f;
// Historia del río: formación del tren de meandros (sin registro) y tramo
// registrado en la rejilla.
constexpr float kSpinupYr = 4000.0f;
constexpr float kHistoryYr = 6000.0f;
// La barra de punta crece hasta cerca de cauce lleno (es la que construye la
// llanura): queda por encima de la lámina de aguas medias.
constexpr float kBarBelowBankfullM = 1.0f;
// Calado de cauce lleno de la sección: el calado medio de régimen de un río
// de este caudal (~5000 m³/s de cauce lleno). La lámina de aguas medias queda
// unos metros por debajo de las barras y asoman playas en las curvas.
constexpr float kTrenchDepthM = 3.5f;
// Calado del eje de un meandro recién abandonado (la poza de la curva, algo
// más honda que el calado medio): con el freático a la cota del río, es lo
// que tarda en colmatarse lo que decide cuántos lagos en herradura quedan.
constexpr float kOxbowDepthM = 4.5f;
// Colmatación por desbordamiento de un río de aguas blancas (mucha carga en
// suspensión): un meandro abandonado pierde la mitad de su calado en uno o
// dos siglos y es una cicatriz con bosque en unos quinientos años (Ucayali,
// Mamoré). En la ventana quedan pocos lagos, los recién cortados.
constexpr float kOverbankRatePerYr = 1.0f / 200.0f;
constexpr float kOverbankFarFraction = 0.3f;
// Talud de reposo del barranco que el río deja al socavar la terraza: arcilla
// y arena sin consolidar se desploman hasta unos 27 grados; con esa pendiente
// lo coloniza el bosque.
constexpr float kBluffReposeTan = 0.5f;
constexpr int kBluffIterations = 60;
constexpr float kDisturbanceKm = 1.0f;
constexpr float kDisturbanceYr = 60.0f;
// Arroyos: cuenca de cabecera (fracción de la que la hidrología fina pide
// para pintar un río: el cauce llega hecho a su nacimiento), y escalas de la
// perturbación y de la heterogeneidad de su orilla (m).
constexpr float kStreamHeadFraction = 0.5f;
constexpr float kStreamDisturbance = 0.4f;
constexpr float kStreamDisturbanceM = 150.0f;
constexpr float kStreamHeterogeneityM = 400.0f;
// Edad de la llanura anterior a la historia simulada y de la terraza.
constexpr float kPreHistoryYr = 3000.0f;
constexpr float kTerraceAgeYr = 1.0e9f;
constexpr float kTerraceMinM = 1.0f;     // relieve del LEM que ya es terraza
constexpr float kAlluviumLithology = 0.7f;

float seed_scalar(const Noise& noise, float a, float b) {
    return std::clamp(noise.fbm(glm::vec3{a, 0.0f, b}, 1) * 1.6f, -1.0f, 1.0f);
}

std::size_t index(int x, int z, int res) {
    return static_cast<std::size_t>(z) * static_cast<std::size_t>(res) + static_cast<std::size_t>(x);
}

struct Frame {
    int sres = 0;
    int margin = 0;
    floodplain::Grid grid;
    glm::vec2 down{1.0f, 0.0f};
    glm::vec2 across{0.0f, 1.0f};
    float side = 1.0f;          // lado de la terraza visible (signo de `across`)
    float channel_v = 0.0f;     // posiciÃ³n inicial del cauce a travÃ©s del valle
    float terrace_v = 0.0f;     // borde de la terraza visible (|v|)
    float half_axis_m = 0.0f;   // semilongitud del eje simulado
};

Frame make_frame(const PriorsContext& ctx) {
    Frame f;
    f.margin = std::max(
        1, static_cast<int>(std::lround(ctx.margin_frac * static_cast<float>(ctx.macro_res - 1))));
    f.sres = ctx.macro_res + 2 * f.margin;
    const float origin = -0.5f * ctx.cfg.size_m - static_cast<float>(f.margin) * ctx.macro_cell;
    f.grid = {f.sres, ctx.macro_cell, glm::vec2{origin}};
    // El valle corre a lo largo del eje del recorte mÃ¡s prÃ³ximo al rumbo
    // regional: el rÃ­o entra y sale por bordes opuestos.
    f.down = std::abs(ctx.axis.x) >= std::abs(ctx.axis.y)
               ? glm::vec2{ctx.axis.x >= 0.0f ? 1.0f : -1.0f, 0.0f}
               : glm::vec2{0.0f, ctx.axis.y >= 0.0f ? 1.0f : -1.0f};
    f.across = {-f.down.y, f.down.x};
    f.side = seed_scalar(ctx.noise, 31.7f, -2.9f) >= 0.0f ? 1.0f : -1.0f;
    f.channel_v = f.side * (kChannelOffsetM + kPortJitterM * seed_scalar(ctx.noise, -6.1f, 44.3f));
    f.terrace_v = kTerraceEdgeM + kPortJitterM * seed_scalar(ctx.noise, 12.2f, 8.8f);
    f.half_axis_m = 0.5f * static_cast<float>(f.sres - 1) * ctx.macro_cell + kAxisExtensionM;
    return f;
}

// Levantamiento de la tierra firme: las dos terrazas que encajan el valle (la
// visible y otra en el margen) con un borde combado por un ruido de baja
// frecuencia; amplitud modulada para que no sea una mesa uniforme.
std::vector<float> terrace_uplift(const PriorsContext& ctx, const Frame& f, int lres) {
    const float extent = static_cast<float>(f.sres - 1) * ctx.macro_cell;
    const float cell = extent / static_cast<float>(lres - 1);
    std::vector<float> u(static_cast<std::size_t>(lres) * static_cast<std::size_t>(lres));
    for (int z = 0; z < lres; ++z) {
        for (int x = 0; x < lres; ++x) {
            const glm::vec2 p = f.grid.origin + cell * glm::vec2{static_cast<float>(x),
                                                                 static_cast<float>(z)};
            const glm::vec3 pw = ctx.noise.warp(glm::vec3{p.x / 1000.0f, 0.0f, p.y / 1000.0f},
                                                kTerraceWarpKm, 0.2f);
            const float v = f.side * glm::dot(glm::vec2{pw.x, pw.z} * 1000.0f, f.across);
            const float near = std::clamp((v - f.terrace_v) / kTerraceRampM, 0.0f, 1.0f);
            const float far = std::clamp((-v - kFarTerraceEdgeM) / kTerraceRampM, 0.0f, 1.0f);
            const float amp =
                0.75f + 0.25f * ctx.noise.fbm(glm::vec3{p.x / 3000.0f, 5.3f, p.y / 3000.0f}, 2);
            u[index(x, z, lres)] = std::max(near, far) * amp;
        }
    }
    return u;
}

// Muestreo bicÃºbico de un campo de la rejilla del LEM en la simulada.
std::vector<float> to_sim_grid(const std::vector<float>& field, int lres, int sres) {
    std::vector<float> out(static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres), 0.0f);
    if (field.size() != static_cast<std::size_t>(lres) * static_cast<std::size_t>(lres)) {
        return out;
    }
    const float k = static_cast<float>(lres - 1) / static_cast<float>(sres - 1);
    for (int z = 0; z < sres; ++z) {
        for (int x = 0; x < sres; ++x) {
            out[index(x, z, sres)] =
                sample_bicubic(field, lres, static_cast<float>(x) * k, static_cast<float>(z) * k);
        }
    }
    return out;
}

struct Terrace {
    std::vector<float> relief;
    std::vector<float> denudation;
    std::vector<float> alluvium;
};

Terrace terrace_relief(const PriorsContext& ctx, const Frame& f) {
    const int lres = std::min(f.sres, kTerraceLemRes);
    const float cell = static_cast<float>(f.sres - 1) * ctx.macro_cell / static_cast<float>(lres - 1);
    LemStats stats;
    const std::vector<float> h =
        run_lem(terrace_uplift(ctx, f, lres), {}, lres, cell, 2.0f * ctx.cfg.mountain_height_m,
                150, {0.0f, 0.0f}, {}, &stats, /*closed_border=*/true);
    Terrace t{to_sim_grid(h, lres, f.sres), to_sim_grid(stats.denudation, lres, f.sres),
              to_sim_grid(stats.alluvium_m, lres, f.sres)};
    for (float& r : t.relief) {
        r = std::max(r, 0.0f);
    }
    return t;
}

meander::Params river_params() {
    const float q = hydraulics::bankfull_discharge_m3s(kExteriorBasinM2);
    meander::Params p;
    p.width_m = hydraulics::bankfull_width_m(q, kValleySlope);
    p.decay_length_m = 1.5f * p.width_m;
    p.cutoff_distance_m = 1.2f * p.width_m;
    p.cutoff_min_arc_m = 5.0f * p.width_m;
    p.node_spacing_m = kAxisSpacingM;
    p.migration_m_yr = kMigrationMYr;
    p.dt_yr = kMeanderDtYr;
    return p;
}

floodplain::Params history_params(std::uint32_t seed) {
    floodplain::Params fp;
    fp.seed = seed;
    fp.spinup_yr = kSpinupYr;
    fp.duration_yr = kHistoryYr;
    fp.record_interval_yr = kMeanderDtYr;
    fp.bar_below_bankfull_m = kBarBelowBankfullM;
    fp.trench_depth_m = kTrenchDepthM;
    fp.thalweg_depth_m = kOxbowDepthM;
    fp.overbank_rate_per_yr = kOverbankRatePerYr;
    fp.overbank_far_fraction = kOverbankFarFraction;
    return fp;
}

meander::Channel initial_channel(const PriorsContext& ctx, const Frame& f, float width_m) {
    meander::Channel ch;
    const int n = static_cast<int>(2.0f * f.half_axis_m / kAxisSpacingM);
    for (int i = 0; i <= n; ++i) {
        const float u = -f.half_axis_m + static_cast<float>(i) * kAxisSpacingM;
        const float wiggle = kInitialWiggle * width_m
                           * ctx.noise.fbm(glm::vec3{u / 700.0f, 17.3f, 2.1f}, 3);
        ch.axis.push_back(f.down * u + f.across * (f.channel_v + wiggle));
    }
    return ch;
}

floodplain::Result run_history(const PriorsContext& ctx, const Frame& f, const meander::Params& mp,
                               const floodplain::Valley& valley, std::vector<float> z0) {
    const Noise& noise = ctx.noise;
    const floodplain::Heterogeneity hetero = [&noise](glm::vec2 p) {
        const glm::vec3 q{p.x / (1000.0f * kBankHeterogeneityKm), 3.7f,
                          p.y / (1000.0f * kBankHeterogeneityKm)};
        return 1.0f + kBankHeterogeneity * noise.fbm(q, 2);
    };
    const meander::BankDisturbance disturb = [&noise](glm::vec2 p, float t) {
        const glm::vec3 q{p.x / (1000.0f * kDisturbanceKm), t / kDisturbanceYr,
                          p.y / (1000.0f * kDisturbanceKm)};
        return kDisturbanceMYr * noise.fbm(q, 2);
    };
    return floodplain::simulate(f.grid, std::move(z0), valley, history_params(ctx.cfg.seed),
                                initial_channel(ctx, f, mp.width_m), mp, hetero, disturb);
}

// Arroyos de la llanura y de la terraza: cada tramo de la red de drenaje migra
// como el río, a su escala, y talla su lecho (terrain/floodplain_streams.h).
std::vector<float> carve_streams(const PriorsContext& ctx, const Frame& f, float river_width_m,
                                 const std::vector<float>& z, const JungleDrainage& drainage,
                                 const std::vector<glm::vec2>& river_axis) {
    const Noise& noise = ctx.noise;
    const floodplain::Heterogeneity hetero = [&noise](glm::vec2 p) {
        const glm::vec3 q{p.x / kStreamHeterogeneityM, 23.1f, p.y / kStreamHeterogeneityM};
        return 1.0f + kBankHeterogeneity * noise.fbm(q, 2);
    };
    const meander::BankDisturbance disturb = [&noise](glm::vec2 p, float t) {
        const glm::vec3 q{p.x / kStreamDisturbanceM, t / kDisturbanceYr,
                          p.y / kStreamDisturbanceM};
        return kStreamDisturbance * noise.fbm(q, 1);
    };
    floodplain::StreamParams sp;
    sp.min_area_m2 = kStreamHeadFraction * ctx.cfg.river_flow_threshold
                   * ctx.cfg.size_m * ctx.cfg.size_m / (1024.0f * 1024.0f);
    sp.river_half_width_m = 0.5f * river_width_m;
    return floodplain::carve_streams(f.grid, z,
                                     {drainage.receiver, drainage.area_m2, drainage.filled_m},
                                     river_axis, sp, hetero, disturb);
}

// Desplome del barranco: donde una celda supera el talud de reposo sobre una
// vecina, la mitad del exceso baja a ella (conserva volumen). El cauce, las
// barras y los diques quedan muy por debajo de ese talud y no se tocan.
void relax_bluffs(std::vector<float>& z, int res, float cell_m) {
    static constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    std::vector<float> delta(z.size());
    for (int it = 0; it < kBluffIterations; ++it) {
        std::fill(delta.begin(), delta.end(), 0.0f);
        bool moved = false;
        for (int cz = 1; cz < res - 1; ++cz) {
            for (int cx = 1; cx < res - 1; ++cx) {
                const std::size_t i = index(cx, cz, res);
                // Reparte hacia la vecina de mayor exceso.
                float worst = 0.0f;
                std::size_t to = i;
                for (int n = 0; n < 8; ++n) {
                    const std::size_t j = index(cx + kDx[n], cz + kDz[n], res);
                    const float reach = cell_m * (n < 4 ? 1.0f : 1.4142f);
                    const float excess = z[i] - z[j] - kBluffReposeTan * reach;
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
        }
        if (!moved) {
            break;
        }
        for (std::size_t i = 0; i < z.size(); ++i) {
            z[i] += delta[i];
        }
    }
}

// Edad, aluvión y denudación de la superficie final: la tierra firme trae los
// del LEM; la llanura, los de la historia del río.
void fill_surface(const PriorsContext& ctx, const Frame& f, const floodplain::Valley& valley,
                  const Terrace& terrace, JungleBuild& b) {
    const floodplain::Result& h = b.history;
    const std::size_t n = h.z.size();
    b.surface_age_yr.resize(n);
    b.alluvium_m.resize(n);
    b.denudation.assign(n, 0.0f);
    const floodplain::Params fp = history_params(ctx.cfg.seed);
    for (std::size_t i = 0; i < n; ++i) {
        const glm::vec2 p = f.grid.origin + f.grid.cell_m * glm::vec2{
            static_cast<float>(i % static_cast<std::size_t>(f.sres)),
            static_cast<float>(i / static_cast<std::size_t>(f.sres))};
        // Más bajo que el fondo de la llanura solo está lo que un cauce corta.
        const bool incised = h.z[i] < valley.bankfull(p) - kBackswampDepthM;
        const bool firm = h.born_yr[i] < 0.0f && terrace.relief[i] > kTerraceMinM && !incised;
        if (firm) {
            b.surface_age_yr[i] = kTerraceAgeYr;
            b.alluvium_m[i] = std::max(terrace.alluvium[i], 0.0f);
            b.denudation[i] = terrace.denudation[i];
            continue;
        }
        b.surface_age_yr[i] = h.born_yr[i] < 0.0f ? h.end_yr + kPreHistoryYr : h.end_yr - h.born_yr[i];
        // Espesor del depósito fluvial sobre el lecho del eje.
        b.alluvium_m[i] = std::max(h.z[i] - (valley.bankfull(p) - fp.thalweg_depth_m), 0.0f);
    }
}

} // namespace

JungleBuild build_jungle(const PriorsContext& ctx) {
    const Frame f = make_frame(ctx);
    const meander::Params mp = river_params();
    floodplain::Valley valley;
    valley.down = f.down;
    valley.inlet = -f.down * f.half_axis_m;
    valley.slope = kValleySlope;
    valley.bankfull_at_inlet_m = kBankfullAtOutletM + kValleySlope * 2.0f * f.half_axis_m;

    Terrace terrace = terrace_relief(ctx, f);
    std::vector<float> z0(terrace.relief.size());
    for (std::size_t i = 0; i < z0.size(); ++i) {
        const glm::vec2 p = f.grid.origin + f.grid.cell_m * glm::vec2{
            static_cast<float>(i % static_cast<std::size_t>(f.sres)),
            static_cast<float>(i / static_cast<std::size_t>(f.sres))};
        z0[i] = valley.bankfull(p) - kBackswampDepthM + terrace.relief[i];
    }

    JungleBuild b;
    b.sres = f.sres;
    b.margin = f.margin;
    b.width_m = mp.width_m;
    b.history = run_history(ctx, f, mp, valley, std::move(z0));
    relax_bluffs(b.history.z, f.sres, f.grid.cell_m);
    b.drainage = river_drainage(b.history.z, f.sres, f.grid, b.history.axis, kExteriorBasinM2);
    b.history.z = carve_streams(ctx, f, mp.width_m, b.history.z, b.drainage, b.history.axis);
    fill_surface(ctx, f, valley, terrace, b);
    b.drainage = river_drainage(b.history.z, f.sres, f.grid, b.history.axis, kExteriorBasinM2);
    return b;
}

namespace {

// Celdas del eje en orden de flujo (muestreo a media celda).
std::vector<std::uint32_t> axis_chain(const std::vector<glm::vec2>& axis,
                                      const floodplain::Grid& grid, int sres) {
    std::vector<std::uint32_t> chain;
    const auto visit = [&](glm::vec2 p) {
        const glm::vec2 g = (p - grid.origin) / grid.cell_m;
        const glm::ivec2 c{static_cast<int>(std::lround(g.x)), static_cast<int>(std::lround(g.y))};
        if (c.x < 0 || c.y < 0 || c.x >= sres || c.y >= sres) {
            return;
        }
        const auto i = static_cast<std::uint32_t>(index(c.x, c.y, sres));
        if (chain.empty() || chain.back() != i) {
            chain.push_back(i);
        }
    };
    for (std::size_t k = 0; k + 1 < axis.size(); ++k) {
        const glm::vec2 d = axis[k + 1] - axis[k];
        const int steps = std::max(1, static_cast<int>(std::ceil(2.0f * glm::length(d) / grid.cell_m)));
        for (int s = 0; s < steps; ++s) {
            visit(axis[k] + d * (static_cast<float>(s) / static_cast<float>(steps)));
        }
    }
    if (!axis.empty()) visit(axis.back());
    return chain;
}

// Priority-flood desde las celdas de `chain`. Al salir una celda de la cola,
// las vecinas más bajas ya tienen su cota definitiva: drena por la de mayor
// pendiente (la más baja sin más favorecería siempre las diagonales); en un
// llano o en una depresión llena, por la celda que la inundó.
void flood_from(const std::vector<std::uint32_t>& chain, const std::vector<float>& z, int sres,
                JungleDrainage& out) {
    struct Item {
        float h;
        std::uint32_t i;
        bool operator>(const Item& o) const { return h > o.h || (h == o.h && i > o.i); }
    };
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    std::vector<std::uint8_t> done(z.size(), 0);
    for (const auto i : chain) {
        if (!done[i]) open.push({z[i], i});
        done[i] = 1;
    }
    while (!open.empty()) {
        const Item c = open.top();
        open.pop();
        const int cx = static_cast<int>(c.i % static_cast<std::uint32_t>(sres));
        const int cz = static_cast<int>(c.i / static_cast<std::uint32_t>(sres));
        float steepest = 0.0f;
        for (int n = 0; n < 9; ++n) {
            const int nx = cx + n % 3 - 1;
            const int nz = cz + n / 3 - 1;
            if (n == 4 || nx < 0 || nz < 0 || nx >= sres || nz >= sres) {
                continue;
            }
            const auto j = static_cast<std::uint32_t>(index(nx, nz, sres));
            if (done[j]) {
                const float slope = (c.h - out.filled_m[j]) / (n % 2 == 0 ? 1.4142f : 1.0f);
                if (slope > steepest) {
                    steepest = slope;
                    out.receiver[c.i] = j;
                }
                continue;
            }
            done[j] = 1;
            out.receiver[j] = c.i;
            out.filled_m[j] = std::max(z[j], c.h);
            open.push({out.filled_m[j], j});
        }
    }
}

// Acumulación del área por orden topológico (Kahn): el eje reordena el árbol.
void accumulate_area(JungleDrainage& d) {
    const auto n = static_cast<std::uint32_t>(d.receiver.size());
    std::vector<std::uint32_t> donors(n, 0);
    for (std::uint32_t i = 0; i < n; ++i) {
        if (d.receiver[i] != i) {
            ++donors[d.receiver[i]];
        }
    }
    std::vector<std::uint32_t> ready;
    for (std::uint32_t i = 0; i < n; ++i) {
        if (donors[i] == 0) {
            ready.push_back(i);
        }
    }
    while (!ready.empty()) {
        const std::uint32_t i = ready.back();
        ready.pop_back();
        const std::uint32_t r = d.receiver[i];
        if (r == i) {
            continue;
        }
        d.area_m2[r] += d.area_m2[i];
        if (--donors[r] == 0) {
            ready.push_back(r);
        }
    }
}

} // namespace

// Red de drenaje del relieve final en la rejilla simulada. El cauce activo
// es la ruta de drenaje del río: sobre una llanura casi plana el árbol D8 de
// un priority-flood no distingue el cauce de su entorno, así que la
// receptora de cada celda del eje es la siguiente del eje y el aporte exterior
// entra por la primera. El resto de la rejilla drena por priority-flood hacia
// la celda por la que sale el cauce (el resto del borde es cerrado).
JungleDrainage river_drainage(const std::vector<float>& z, int sres, const floodplain::Grid& grid,
                              const std::vector<glm::vec2>& axis, float inflow_m2) {
    const std::vector<std::uint32_t> chain = axis_chain(axis, grid, sres);
    JungleDrainage out;
    out.receiver.resize(z.size());
    std::iota(out.receiver.begin(), out.receiver.end(), 0u);
    out.area_m2.assign(z.size(), grid.cell_m * grid.cell_m);
    out.filled_m = z;
    if (chain.empty()) {
        return out;
    }
    flood_from(chain, z, sres, out);
    // La última aparición de una celda en el eje manda: su receptora tiene
    // siempre un índice de eje mayor, así que no hay ciclos.
    for (std::size_t k = 0; k + 1 < chain.size(); ++k) {
        out.receiver[chain[k]] = chain[k + 1];
    }
    out.receiver[chain.back()] = chain.back();
    out.area_m2[chain.front()] += inflow_m2;
    accumulate_area(out);
    return out;
}

MacroPriors jungle_priors(const PriorsContext& ctx) {
    JungleBuild b = build_jungle(ctx);
    MacroPriors p;
    p.res = b.sres;
    p.margin = b.margin;
    p.cliff.assign(static_cast<std::size_t>(ctx.macro_res) * ctx.macro_res, 0.0f);
    p.lithology.assign(b.history.z.size(), kAlluviumLithology);
    p.surface_age_yr = std::move(b.surface_age_yr);
    p.relief_stats.alluvium_m = std::move(b.alluvium_m);
    p.relief_stats.denudation = std::move(b.denudation);
    p.relief_stats.drainage_m2 = std::move(b.drainage.area_m2);
    p.relief_stats.receiver = std::move(b.drainage.receiver);
    p.relief_stats.filled_m = std::move(b.drainage.filled_m);
    p.relief = std::move(b.history.z);
    return p;
}

} // namespace terrain
