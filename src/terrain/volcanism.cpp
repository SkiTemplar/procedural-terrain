#include "terrain/volcanism.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <execution>
#include <numeric>

namespace terrain::volcanic {

namespace {

constexpr float kGravity = 9.81f;
constexpr float kStefanBoltzmann = 5.670374e-8f;
// Película de lava por debajo de la cual la celda se congela en el acto: no
// tiene inercia térmica ni espesor que pueda superar el umbral de Bingham.
constexpr float kMinLavaM = 0.05f;
// Fracción máxima del volumen de una celda que puede salir en un paso, y de
// la diferencia de superficie con cada vecina (estabilidad del esquema
// explícito: ni vaciado ni inversión de pendiente en un paso).
constexpr float kCourant = 0.35f;
constexpr float kMaxStepS = 6.0f * 3600.0f;
constexpr int kMaxSteps = 40000;
// Tras cerrar la boca, la lava aún puede drenar el canal; pasado este
// múltiplo de la duración de la emisión, lo que quede se congela en su sitio.
constexpr float kDrainTimeFactor = 2.0f;
// Un depósito de más de este espesor entierra el suelo: la superficie pasa
// a ser nueva (sin suelo ni vegetación).
constexpr float kBurialM = 0.5f;
// Tope de trabajo de la relajación por celda de la ventana (seguridad).
constexpr int kRelaxPopsPerCell = 2000;

constexpr int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
constexpr float kDiag = 1.41421356f;
// Reparto del perímetro de la celda entre sus 8 vecinas para el ancho de
// cada frente de flujo: 4·w_o + 4·w_d = 4 celdas, con w_d = w_o/√2.
constexpr float kOrthoWidth = 0.5857864f;
constexpr float kDiagWidth = 0.4142136f;

float neighbor_dist(int k) noexcept {
    return k < 4 ? 1.0f : kDiag;
}

float neighbor_width(int k) noexcept {
    return k < 4 ? kOrthoWidth : kDiagWidth;
}

Window clamp_window(Window w, int res) noexcept {
    w.x0 = std::max(w.x0, 0);
    w.z0 = std::max(w.z0, 0);
    w.x1 = std::min(w.x1, res - 1);
    w.z1 = std::min(w.z1, res - 1);
    return w;
}

Window grow(Window w, int by, int res) noexcept {
    return clamp_window({w.x0 - by, w.z0 - by, w.x1 + by, w.z1 + by}, res);
}

Window include(Window w, int x, int z) noexcept {
    if (w.empty()) {
        return {x, z, x, z};
    }
    return {std::min(w.x0, x), std::min(w.z0, z), std::max(w.x1, x), std::max(w.z1, z)};
}

std::vector<int> rows_of(const Window& w) {
    std::vector<int> rows(static_cast<std::size_t>(std::max(0, w.z1 - w.z0 + 1)));
    std::iota(rows.begin(), rows.end(), w.z0);
    return rows;
}

// Celdas de la boca: disco de radio vent_radius_cells (al menos la celda
// central), dentro del grid.
std::vector<std::size_t> vent_cells(const Edifice& ed, glm::vec2 vent, float radius) {
    std::vector<std::size_t> cells;
    const int r = static_cast<int>(std::ceil(radius));
    const int cx = static_cast<int>(std::lround(vent.x));
    const int cz = static_cast<int>(std::lround(vent.y));
    for (int dz = -r; dz <= r; ++dz) {
        for (int dx = -r; dx <= r; ++dx) {
            const int x = cx + dx;
            const int z = cz + dz;
            if (ed.inside(x, z) && static_cast<float>(dx * dx + dz * dz) <= radius * radius) {
                cells.push_back(ed.idx(x, z));
            }
        }
    }
    if (cells.empty() && ed.inside(cx, cz)) {
        cells.push_back(ed.idx(cx, cz));
    }
    return cells;
}

// Por debajo de estas filas la ventana se recorre en serie: el reparto entre
// hilos cuesta más que el trabajo.
constexpr int kParallelRows = 48;

template <typename Fn>
void for_rows(const Window& w, const Fn& fn) {
    if (w.z1 - w.z0 + 1 < kParallelRows) {
        for (int z = w.z0; z <= w.z1; ++z) {
            fn(z);
        }
        return;
    }
    const auto rows = rows_of(w);
    std::for_each(std::execution::par, rows.begin(), rows.end(), fn);
}

// Estado del autómata de lava: espesor y temperatura de núcleo por celda,
// con doble búfer para que la actualización en paralelo sea determinista.
struct LavaField {
    std::vector<float> h;
    std::vector<float> temp;
    std::vector<float> h_next;
    std::vector<float> temp_next;
    std::vector<float> flux;      // m³/s de la celda a cada una de sus 8 vecinas
    std::vector<float> out_rate;  // m³/s que sale de la celda
    std::vector<float> deposit;   // espesor solidificado de esta colada
    std::vector<float> row_dt;    // dt estable por fila (reducción determinista)
    std::vector<Window> row_live; // caja de lava fundida por fila
};

// Caudal de Bingham por la cara de anchura `width` con desnivel de
// superficie `drop` a distancia `dist` (Dragoni 1989; forma de MAGFLOW,
// Vicari et al. 2007): solo fluye si el espesor supera el crítico
// h_cr = S_y/sin α, con q = S_y h_cr² w / (3ν) · (a³ − 3a²/2 + 1/2), a = h/h_cr.
float bingham_flux(float h, float drop, float dist, float width, float yield_m,
                   float kin_visc) noexcept {
    const float sin_a = drop / std::sqrt(drop * drop + dist * dist);
    const float h_cr = yield_m / sin_a;
    if (h <= h_cr) {
        return 0.0f;
    }
    const float a = h / h_cr;
    return yield_m * h_cr * h_cr * width / (3.0f * kin_visc)
         * (a * a * a - 1.5f * a * a + 0.5f);
}

// Fase 1: caudal hacia cada vecina, caudal total de salida y paso estable de
// cada celda. Devuelve el dt global (mínimo determinista por filas).
float outflow_pass(const Edifice& ed, LavaField& f, const Window& w,
                   const LavaRheology& r) {
    std::vector<float>& row_dt = f.row_dt;
    const float area = ed.cell_m * ed.cell_m;
    for_rows(w, [&](int z) {
        float best = kMaxStepS;
        for (int x = w.x0; x <= w.x1; ++x) {
            const std::size_t i = ed.idx(x, z);
            float* q_out = &f.flux[i * 8];
            std::fill(q_out, q_out + 8, 0.0f);
            f.out_rate[i] = 0.0f;
            const float h = f.h[i];
            if (h <= kMinLavaM) {
                continue;
            }
            const float under = std::max(r.vent_temp_k - f.temp[i], 0.0f);
            const float yield_m = r.yield_vent_pa
                                * std::exp2(3.3219281f * r.yield_decades_per_k * under)
                                / (r.density * kGravity);
            const float kin_visc = r.viscosity_vent_pas
                                 * std::exp2(3.3219281f * r.viscosity_decades_per_k * under)
                                 / r.density;
            const float surf = ed.ground[i] + h;
            float out = 0.0f;
            float cap = kMaxStepS;
            for (int k = 0; k < 8; ++k) {
                const int nx = x + kDx[k];
                const int nz = z + kDz[k];
                if (!ed.inside(nx, nz)) {
                    continue;
                }
                const std::size_t j = ed.idx(nx, nz);
                const float drop = surf - (ed.ground[j] + f.h[j]);
                if (drop <= 0.0f) {
                    continue;
                }
                const float q = bingham_flux(h, drop, neighbor_dist(k) * ed.cell_m,
                                             neighbor_width(k) * ed.cell_m, yield_m,
                                             kin_visc);
                if (q <= 0.0f) {
                    continue;
                }
                q_out[k] = q;
                out += q;
                cap = std::min(cap, kCourant * drop * area / q);
            }
            if (out > 0.0f) {
                cap = std::min(cap, kCourant * h * area / out);
            }
            f.out_rate[i] = out;
            best = std::min(best, cap);
        }
        row_dt[static_cast<std::size_t>(z)] = best;
    });
    return *std::min_element(row_dt.begin() + w.z0, row_dt.begin() + w.z1 + 1);
}

// Fase 2: cada celda reúne lo que le mandan sus vecinas y advecta el calor
// con la lava.
void transfer_pass(const Edifice& ed, LavaField& f, const Window& w, float dt) {
    for_rows(w, [&](int z) {
        for (int x = w.x0; x <= w.x1; ++x) {
            const std::size_t i = ed.idx(x, z);
            float vol_in = 0.0f;
            float heat_in = 0.0f;
            for (int k = 0; k < 8; ++k) {
                const int nx = x - kDx[k];
                const int nz = z - kDz[k];
                if (!ed.inside(nx, nz)) {
                    continue;
                }
                const std::size_t j = ed.idx(nx, nz);
                const float q = f.flux[j * 8 + static_cast<std::size_t>(k)];
                if (q <= 0.0f) {
                    continue;
                }
                vol_in += q;
                heat_in += q * f.temp[j];
            }
            const float area = ed.cell_m * ed.cell_m;
            const float v_old = f.h[i] * area;
            const float v_out = f.out_rate[i] * dt;
            const float v_new = std::max(v_old - v_out + vol_in * dt, 0.0f);
            const float heat = (v_old - v_out) * f.temp[i] + heat_in * dt;
            f.h_next[i] = v_new / area;
            f.temp_next[i] = v_new > 0.0f ? std::max(heat / v_new, 0.0f) : 0.0f;
        }
    });
    f.h.swap(f.h_next);
    f.temp.swap(f.temp_next);
}

// Enfriamiento radiativo exacto de dT/dt = −k T⁴ (incondicionalmente
// estable) y solidificación por debajo del solidus o en película. Devuelve
// la caja de la lava que sigue fundida (vacía si no queda).
Window cool_and_solidify(Edifice& ed, LavaField& f, const Window& w, float dt,
                         const LavaRheology& r, float time_yr) {
    std::vector<Window>& row_live = f.row_live;
    const float k0 = r.hot_fraction * r.emissivity * kStefanBoltzmann
                   / (r.density * r.heat_capacity);
    for_rows(w, [&](int z) {
        Window live;
        for (int x = w.x0; x <= w.x1; ++x) {
            const std::size_t i = ed.idx(x, z);
            const float h = f.h[i];
            if (h <= 0.0f) {
                continue;
            }
            const float t = f.temp[i];
            const float k = k0 / std::max(h, kMinLavaM);
            const float t_new = std::pow(1.0f / (t * t * t) + 3.0f * k * dt, -1.0f / 3.0f);
            if (t_new <= r.solidus_k || h <= kMinLavaM) {
                ed.ground[i] += h;
                ed.loose_m[i] = 0.0f;
                ed.born_yr[i] = time_yr;
                ed.lithology[i] = 0.0f;
                f.deposit[i] += h;
                f.h[i] = 0.0f;
                f.temp[i] = 0.0f;
                continue;
            }
            f.temp[i] = t_new;
            live = include(live, x, z);
        }
        row_live[static_cast<std::size_t>(z)] = live;
    });
    Window box;
    for (int z = w.z0; z <= w.z1; ++z) {
        const Window& rw = row_live[static_cast<std::size_t>(z)];
        if (!rw.empty()) {
            box = include(include(box, rw.x0, rw.z0), rw.x1, rw.z1);
        }
    }
    return box;
}

// La lava que alcanza el borde del grid sale del dominio simulado.
double export_border(const Edifice& ed, LavaField& f, const Window& w) {
    double out = 0.0;
    const double area = static_cast<double>(ed.cell_m) * ed.cell_m;
    const int last = ed.res - 1;
    const auto drain = [&](int x, int z) {
        const std::size_t i = ed.idx(x, z);
        out += static_cast<double>(f.h[i]) * area;
        f.h[i] = 0.0f;
        f.temp[i] = 0.0f;
    };
    for (int x = w.x0; x <= w.x1; ++x) {
        if (w.z0 == 0) {
            drain(x, 0);
        }
        if (w.z1 == last) {
            drain(x, last);
        }
    }
    for (int z = w.z0; z <= w.z1; ++z) {
        if (w.x0 == 0) {
            drain(0, z);
        }
        if (w.x1 == last) {
            drain(last, z);
        }
    }
    return out;
}

// Congela en su sitio toda la lava que quede (la topografía final es la
// misma: el enfriamiento in situ no la cambia).
void freeze_all(Edifice& ed, LavaField& f, const Window& w, float time_yr) {
    for (int z = w.z0; z <= w.z1; ++z) {
        for (int x = w.x0; x <= w.x1; ++x) {
            const std::size_t i = ed.idx(x, z);
            if (f.h[i] <= 0.0f) {
                continue;
            }
            ed.ground[i] += f.h[i];
            ed.loose_m[i] = 0.0f;
            ed.born_yr[i] = time_yr;
            ed.lithology[i] = 0.0f;
            f.deposit[i] += f.h[i];
            f.h[i] = 0.0f;
        }
    }
}

void summarize_flow(const Edifice& ed, const LavaField& f, const Window& w,
                    glm::vec2 vent, LavaFlowReport& rep) {
    for (int z = w.z0; z <= w.z1; ++z) {
        for (int x = w.x0; x <= w.x1; ++x) {
            const float d = f.deposit[ed.idx(x, z)];
            if (d <= 0.0f) {
                continue;
            }
            rep.max_thickness_m = std::max(rep.max_thickness_m, d);
            const float r = glm::length(glm::vec2{static_cast<float>(x), static_cast<float>(z)}
                                        - vent)
                          * ed.cell_m;
            rep.runout_m = std::max(rep.runout_m, r);
        }
    }
}

} // namespace

Edifice::Edifice(int res_, float cell_m_, float substrate_born_yr)
    : res(res_), cell_m(cell_m_),
      ground(static_cast<std::size_t>(res_) * static_cast<std::size_t>(res_), 0.0f),
      loose_m(ground.size(), 0.0f),
      born_yr(ground.size(), substrate_born_yr),
      lithology(ground.size(), 0.5f) {}

double Edifice::volume_m3() const {
    double sum = 0.0;
    for (const float g : ground) {
        sum += static_cast<double>(g);
    }
    return sum * static_cast<double>(cell_m) * static_cast<double>(cell_m);
}

LavaFlowReport erupt_lava(Edifice& ed, const LavaEruption& ev, const LavaRheology& rheo) {
    LavaFlowReport rep;
    const std::size_t n = ed.ground.size();
    LavaField f;
    f.h.assign(n, 0.0f);
    f.temp.assign(n, 0.0f);
    f.h_next.assign(n, 0.0f);
    f.temp_next.assign(n, 0.0f);
    f.flux.assign(n * 8, 0.0f);
    f.out_rate.assign(n, 0.0f);
    f.row_dt.assign(static_cast<std::size_t>(ed.res), kMaxStepS);
    f.row_live.assign(static_cast<std::size_t>(ed.res), Window{});
    f.deposit.assign(n, 0.0f);

    const std::vector<std::size_t> vent = vent_cells(ed, ev.vent, ev.vent_radius_cells);
    if (vent.empty() || ev.volume_m3 <= 0.0 || ev.rate_m3s <= 0.0f) {
        return rep;
    }
    Window win;
    for (const std::size_t i : vent) {
        win = include(win, static_cast<int>(i % static_cast<std::size_t>(ed.res)),
                      static_cast<int>(i / static_cast<std::size_t>(ed.res)));
    }
    win = grow(win, 1, ed.res);

    const float area = ed.cell_m * ed.cell_m;
    const float vent_area = area * static_cast<float>(vent.size());
    const float emit_s = static_cast<float>(ev.volume_m3) / ev.rate_m3s;
    double remaining = ev.volume_m3;
    float clock_s = 0.0f;
    for (int step = 0; step < kMaxSteps; ++step) {
        float dt = outflow_pass(ed, f, win, rheo);
        // Sin emisión y sin celda que fluya de forma apreciable, la colada
        // está parada: lo que queda se enfría en su sitio.
        if (remaining <= 0.0 && dt >= kMaxStepS) {
            break;
        }
        if (remaining > 0.0) {
            // La boca no puede subir más de una fracción de su propio
            // espesor por paso (más un metro para el arranque).
            float vent_h = 0.0f;
            for (const std::size_t i : vent) {
                vent_h += f.h[i];
            }
            vent_h /= static_cast<float>(vent.size());
            dt = std::min(dt, kCourant * (vent_h + 1.0f) * vent_area / ev.rate_m3s);
        }
        transfer_pass(ed, f, win, dt);
        if (remaining > 0.0) {
            const double add = std::min(remaining, static_cast<double>(ev.rate_m3s) * dt);
            remaining -= add;
            rep.emitted_m3 += add;
            const float dh = static_cast<float>(add) / vent_area;
            for (const std::size_t i : vent) {
                const float h_new = f.h[i] + dh;
                f.temp[i] = (f.h[i] * f.temp[i] + dh * rheo.vent_temp_k) / h_new;
                f.h[i] = h_new;
            }
        }
        rep.exported_m3 += export_border(ed, f, win);
        const Window live_box = cool_and_solidify(ed, f, win, dt, rheo, ev.time_yr);
        clock_s += dt;
        rep.steps = step + 1;
        if (remaining <= 0.0
            && (live_box.empty() || clock_s > (1.0f + kDrainTimeFactor) * emit_s)) {
            break;
        }
        if (!live_box.empty()) {
            // La ventana solo crece: así los dos búferes quedan a cero fuera.
            const Window next = grow(live_box, 1, ed.res);
            win = clamp_window({std::min(win.x0, next.x0), std::min(win.z0, next.z0),
                                std::max(win.x1, next.x1), std::max(win.z1, next.z1)},
                               ed.res);
        }
    }
    freeze_all(ed, f, win, ev.time_yr);
    summarize_flow(ed, f, win, ev.vent, rep);
    relax_slopes(ed, win, ev.time_yr, rheo.front_repose_tan, rheo.front_repose_tan);
    return rep;
}

TephraDeposit deposit_tephra(Edifice& ed, const TephraEruption& ev) {
    const std::size_t n = ed.ground.size();
    std::vector<float> plume(n);
    std::vector<float> ballistic(n);
    const glm::vec2 wind = glm::length(ev.wind_to) > 0.0f ? glm::normalize(ev.wind_to)
                                                          : glm::vec2{1.0f, 0.0f};
    const float elong = std::max(ev.elongation, 1.0f);
    std::vector<int> rows(static_cast<std::size_t>(ed.res));
    std::iota(rows.begin(), rows.end(), 0);
    std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int z) {
        for (int x = 0; x < ed.res; ++x) {
            const glm::vec2 d =
                (glm::vec2{static_cast<float>(x), static_cast<float>(z)} - ev.vent) * ed.cell_m;
            const float u = glm::dot(d, wind);
            const float v = wind.x * d.y - wind.y * d.x;
            const float u_s = u > 0.0f ? u / elong : u;
            const std::size_t i = ed.idx(x, z);
            plume[i] = std::exp(-std::sqrt(u_s * u_s + v * v) / ev.plume_decay_m);
            const float r = glm::length(d) / ev.ballistic_range_m;
            ballistic[i] = r * std::exp(-r);
        }
    });
    // Cada kernel se normaliza con su integral sobre el plano infinito: lo
    // que cae fuera del grid sale del dominio (la ceniza distal viaja decenas
    // de km). Si la suma discreta supera a la analítica (muestreo grueso del
    // pico), se normaliza con ella para no crear masa.
    const double area = static_cast<double>(ed.cell_m) * ed.cell_m;
    const double pi = 3.14159265358979;
    const double lp = ev.plume_decay_m;
    const double lb = ev.ballistic_range_m;
    const double sum_p =
        std::max(std::accumulate(plume.begin(), plume.end(), 0.0) * area,
                 (1.0 + static_cast<double>(elong)) * pi * lp * lp);
    const double sum_b =
        std::max(std::accumulate(ballistic.begin(), ballistic.end(), 0.0) * area,
                 4.0 * pi * lb * lb);
    const double vol_b = ev.volume_m3 * std::clamp(ev.ballistic_frac, 0.0f, 1.0f);
    const double vol_p = ev.volume_m3 - vol_b;
    const double kp = vol_p / sum_p;
    const double kb = vol_b / sum_b;
    TephraDeposit out;
    Window& touched = out.window;
    for (int z = 0; z < ed.res; ++z) {
        for (int x = 0; x < ed.res; ++x) {
            const std::size_t i = ed.idx(x, z);
            const auto t = static_cast<float>(kp * plume[i] + kb * ballistic[i]);
            if (t <= 0.0f) {
                continue;
            }
            ed.ground[i] += t;
            ed.loose_m[i] += t;
            out.deposited_m3 += static_cast<double>(t) * area;
            if (t >= kBurialM) {
                ed.born_yr[i] = ev.time_yr;
                ed.lithology[i] = 1.0f;
            }
            if (t >= 0.05f) {
                touched = include(touched, x, z);
            }
        }
    }
    return out;
}

double excavate_crater(Edifice& ed, glm::vec2 center, float radius_m, float depth_m,
                       float time_yr) {
    const float r_cells = radius_m / ed.cell_m;
    const int r = static_cast<int>(std::ceil(r_cells));
    const int cx = static_cast<int>(std::lround(center.x));
    const int cz = static_cast<int>(std::lround(center.y));
    double removed = 0.0;
    for (int dz = -r; dz <= r; ++dz) {
        for (int dx = -r; dx <= r; ++dx) {
            const int x = cx + dx;
            const int z = cz + dz;
            if (!ed.inside(x, z)) {
                continue;
            }
            const float q = glm::length(glm::vec2{static_cast<float>(x), static_cast<float>(z)}
                                        - center)
                          / r_cells;
            if (q >= 1.0f) {
                continue;
            }
            const float cut = depth_m * (1.0f - q * q);
            const std::size_t i = ed.idx(x, z);
            ed.ground[i] -= cut;
            ed.loose_m[i] = std::max(ed.loose_m[i] - cut, 0.0f);
            ed.born_yr[i] = time_yr;
            removed += static_cast<double>(cut);
        }
    }
    return removed * static_cast<double>(ed.cell_m) * ed.cell_m;
}

double collapse_pit(Edifice& ed, glm::vec2 center, const PitShape& shape, float depth_m,
                    float time_yr) {
    const float r_cells = shape.radius_m / ed.cell_m;
    const float max_lobe = 1.0f + std::abs(shape.elongation) + std::abs(shape.lobes);
    const int r = static_cast<int>(std::ceil(r_cells * max_lobe)) + 1;
    const int cx = static_cast<int>(std::lround(center.x));
    const int cz = static_cast<int>(std::lround(center.y));
    double sunk = 0.0;
    for (int dz = -r; dz <= r; ++dz) {
        for (int dx = -r; dx <= r; ++dx) {
            const int x = cx + dx;
            const int z = cz + dz;
            if (!ed.inside(x, z)) {
                continue;
            }
            const glm::vec2 off = glm::vec2{static_cast<float>(x), static_cast<float>(z)} - center;
            const float d = glm::length(off);
            // Falla anular alargada según el esfuerzo regional (eje del rift)
            // y con lóbulos de los bloques que bajan a destiempo.
            const float theta = std::atan2(off.y, off.x);
            const float ring = r_cells
                             * (1.0f + shape.elongation * std::cos(2.0f * (theta - shape.axis_rad))
                                + shape.lobes * std::cos(3.0f * theta + shape.lobe_phase));
            // Anillo de falla de una celda de ancho: el pistón baja entero
            // dentro y la celda partida baja en proporción.
            const float inside = std::clamp(ring + 0.5f - d, 0.0f, 1.0f);
            if (inside <= 0.0f) {
                continue;
            }
            const float drop = depth_m * inside;
            const std::size_t i = ed.idx(x, z);
            ed.ground[i] -= drop;
            ed.loose_m[i] = std::max(ed.loose_m[i] - drop, 0.0f);
            ed.born_yr[i] = time_yr;
            sunk += static_cast<double>(drop);
        }
    }
    return sunk * static_cast<double>(ed.cell_m) * ed.cell_m;
}

void relax_slopes(Edifice& ed, Window win, float fresh_yr, float repose_tan,
                  float wall_tan, bool every_wall) {
    if (win.empty()) {
        return;
    }
    win = grow(win, 1, ed.res);
    const std::size_t n = ed.ground.size();
    std::vector<std::uint8_t> queued(n, 0);
    std::deque<std::size_t> work;
    for (int z = win.z0; z <= win.z1; ++z) {
        for (int x = win.x0; x <= win.x1; ++x) {
            work.push_back(ed.idx(x, z));
            queued[ed.idx(x, z)] = 1;
        }
    }
    const long long budget = static_cast<long long>(kRelaxPopsPerCell)
                           * static_cast<long long>(work.size());
    const float cell = ed.cell_m;
    for (long long pops = 0; !work.empty() && pops < budget; ++pops) {
        const std::size_t i = work.front();
        work.pop_front();
        queued[i] = 0;
        const int x = static_cast<int>(i % static_cast<std::size_t>(ed.res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(ed.res));
        const bool fresh = every_wall || ed.born_yr[i] == fresh_yr;
        float excess[8] = {};
        float sum_excess = 0.0f;
        float max_loose = 0.0f;
        float max_wall = 0.0f;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kDx[k];
            const int nz = z + kDz[k];
            if (!ed.inside(nx, nz)) {
                continue;
            }
            const float drop = ed.ground[i] - ed.ground[ed.idx(nx, nz)];
            const float dist = neighbor_dist(k) * cell;
            const float e = drop - repose_tan * dist;
            if (e > 0.0f) {
                excess[k] = e;
                sum_excess += e;
                max_loose = std::max(max_loose, e);
                max_wall = std::max(max_wall, drop - wall_tan * dist);
            }
        }
        if (sum_excess <= 0.0f) {
            continue;
        }
        float move = std::min(ed.loose_m[i], 0.5f * max_loose);
        if (fresh && max_wall > 0.0f) {
            move = std::max(move, 0.5f * max_wall);
        }
        if (move < 1e-3f) {
            continue;
        }
        ed.ground[i] -= move;
        ed.loose_m[i] = std::max(ed.loose_m[i] - move, 0.0f);
        for (int k = 0; k < 8; ++k) {
            if (excess[k] <= 0.0f) {
                continue;
            }
            const std::size_t j = ed.idx(x + kDx[k], z + kDz[k]);
            const float part = move * excess[k] / sum_excess;
            ed.ground[j] += part;
            ed.loose_m[j] += part;
            if (part >= kBurialM) {
                ed.born_yr[j] = fresh_yr;
                ed.lithology[j] = 1.0f;
            }
        }
        for (int k = -1; k < 8; ++k) {
            const int nx = k < 0 ? x : x + kDx[k];
            const int nz = k < 0 ? z : z + kDz[k];
            if (!ed.inside(nx, nz)) {
                continue;
            }
            const std::size_t j = ed.idx(nx, nz);
            if (!queued[j]) {
                queued[j] = 1;
                work.push_back(j);
            }
        }
    }
}

} // namespace terrain::volcanic
