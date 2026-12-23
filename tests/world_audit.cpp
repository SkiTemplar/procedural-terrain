#include "world_audit.h"

#include "terrain/world_recipe.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <queue>
#include <stdexcept>

namespace audit {

namespace {

constexpr int kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr int kDz[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
constexpr float kInf = std::numeric_limits<float>::infinity();

constexpr float kSpikeM = 4.0f;    // vértice suelto sobre o bajo sus 8 vecinos
constexpr float kFloatM = 1.0f;    // lámina por encima de una vecina seca
constexpr float kLakeTiltM = 0.05f; // desnivel dentro de un mismo lago
constexpr float kUphillM = 0.05f;  // lámina que sube aguas abajo
constexpr float kFoldM = 1.5f;     // desnivel a lo ancho no explicado por el eje
constexpr float kDeepM = 0.05f;    // terreno por encima de su propia lámina

class Audit {
public:
    explicit Audit(const terrain::TerrainData& d)
        : d_(d), res_(d.height.resolution()), axis_(axis_cells()) {}

    Report run() {
        spikes();
        water_heights();
        lakes();
        rivers();
        return std::move(report_);
    }

private:
    [[nodiscard]] std::size_t idx(int x, int z) const {
        return static_cast<std::size_t>(z) * static_cast<std::size_t>(res_)
             + static_cast<std::size_t>(x);
    }
    [[nodiscard]] float h(std::size_t i) const { return d_.height.data()[i]; }
    [[nodiscard]] float wl(std::size_t i) const { return d_.hydrology.water_level[i]; }
    [[nodiscard]] bool wet(std::size_t i) const { return !std::isnan(wl(i)); }
    [[nodiscard]] bool sea(std::size_t i) const {
        return recipe_.has_ocean && h(i) <= d_.config.sea_level;
    }
    [[nodiscard]] bool river(std::size_t i) const {
        return wet(i) && d_.hydrology.lake[i] == 0 && !sea(i)
            && wl(i) > d_.config.sea_level + 0.05f;
    }

    Defect& defect(const std::string& name) {
        for (Defect& d : report_.defects) {
            if (d.name == name) {
                return d;
            }
        }
        report_.defects.push_back({name});
        return report_.defects.back();
    }
    void add(const std::string& name, int x, int z, float value) {
        Defect& d = defect(name);
        ++d.cells;
        if (std::abs(value) > std::abs(d.worst) || d.cells == 1) {
            d.worst = value;
            d.x_m = d_.height.world_x(x);
            d.z_m = d_.height.world_z(z);
        }
    }

    // Eje: celdas de río con caudal; su receptora es la vecina de menor caudal
    // entre las que superan el propio (la siguiente de la cadena D8).
    [[nodiscard]] std::vector<std::uint8_t> axis_cells() const {
        std::vector<std::uint8_t> a(d_.hydrology.flow.size(), 0);
        // Umbral de río de compute_hydrology: en celdas de un mapa de 1024².
        const float side = static_cast<float>(res_) / 1024.0f;
        const float min_flow = d_.config.river_flow_threshold * side * side;
        for (std::size_t i = 0; i < a.size(); ++i) {
            a[i] = river(i) && d_.hydrology.flow[i] >= min_flow ? 1 : 0;
        }
        return a;
    }
    [[nodiscard]] std::size_t receiver(int x, int z) const {
        const std::size_t i = idx(x, z);
        std::size_t best = i;
        float flow = kInf;
        for (int n = 0; n < 8; ++n) {
            const int nx = x + kDx[n];
            const int nz = z + kDz[n];
            if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                continue;
            }
            const std::size_t j = idx(nx, nz);
            const float f = d_.hydrology.flow[j];
            if (f > d_.hydrology.flow[i] && f < flow) {
                flow = f;
                best = j;
            }
        }
        return best;
    }

    // El caudal del río alóctono agota la mantisa del float y se satura en el
    // borde: una vecina con el mismo caudal también continúa la cadena.
    [[nodiscard]] bool tied(int x, int z) const {
        const auto& flow = d_.hydrology.flow;
        for (int n = 0; n < 8; ++n) {
            if (flow[idx(x + kDx[n], z + kDz[n])] == flow[idx(x, z)]) {
                return true;
            }
        }
        return false;
    }

    void spikes() {
        defect("no finito");
        defect("pico");
        defect("pozo");
        for (int z = 1; z < res_ - 1; ++z) {
            for (int x = 1; x < res_ - 1; ++x) {
                const std::size_t i = idx(x, z);
                if (!std::isfinite(h(i))) {
                    add("no finito", x, z, 1.0f);
                    continue;
                }
                float lo = kInf;
                float hi = -kInf;
                for (int n = 0; n < 8; ++n) {
                    const float v = h(idx(x + kDx[n], z + kDz[n]));
                    lo = std::min(lo, v);
                    hi = std::max(hi, v);
                }
                if (h(i) - hi > kSpikeM) {
                    add("pico", x, z, h(i) - hi);
                } else if (lo - h(i) > kSpikeM) {
                    add("pozo", x, z, lo - h(i));
                }
            }
        }
    }

    void water_heights() {
        defect("agua bajo tierra");
        defect("agua flotando");
        for (int z = 2; z < res_ - 2; ++z) {
            for (int x = 2; x < res_ - 2; ++x) {
                const std::size_t i = idx(x, z);
                if (!wet(i)) {
                    continue;
                }
                report_.river_cells += river(i) ? 1 : 0;
                if (h(i) - wl(i) > kDeepM) {
                    add("agua bajo tierra", x, z, h(i) - wl(i));
                }
                // Orilla: ninguna vecina seca queda por debajo de la lámina
                // más baja del entorno (en una cascada, la de aguas abajo).
                float low = wl(i);
                for (int n = 0; n < 8; ++n) {
                    const std::size_t j = idx(x + kDx[n], z + kDz[n]);
                    low = wet(j) ? std::min(low, wl(j)) : low;
                }
                float drop = 0.0f;
                for (int n = 0; n < 8; ++n) {
                    const std::size_t j = idx(x + kDx[n], z + kDz[n]);
                    if (!wet(j) && !sea(j)) {
                        drop = std::max(drop, low - h(j));
                    }
                }
                if (drop > kFloatM) {
                    add("agua flotando", x, z, drop);
                }
            }
        }
    }

    void lakes() {
        defect("lago inclinado");
        std::vector<std::uint8_t> seen(d_.hydrology.lake.size(), 0);
        for (int z = 0; z < res_; ++z) {
            for (int x = 0; x < res_; ++x) {
                const std::size_t i = idx(x, z);
                if (d_.hydrology.lake[i] == 0 || !wet(i) || seen[i] != 0) {
                    continue;
                }
                float tilt = 0.0f;
                std::size_t at = i;
                std::queue<std::size_t> q;
                q.push(i);
                seen[i] = 1;
                while (!q.empty()) {
                    const std::size_t k = q.front();
                    q.pop();
                    const int kx = static_cast<int>(k % static_cast<std::size_t>(res_));
                    const int kz = static_cast<int>(k / static_cast<std::size_t>(res_));
                    for (int n = 0; n < 8; ++n) {
                        const int nx = kx + kDx[n];
                        const int nz = kz + kDz[n];
                        if (nx < 0 || nz < 0 || nx >= res_ || nz >= res_) {
                            continue;
                        }
                        const std::size_t j = idx(nx, nz);
                        if (d_.hydrology.lake[j] == 0 || !wet(j)) {
                            continue;
                        }
                        if (std::abs(wl(j) - wl(k)) > tilt) {
                            tilt = std::abs(wl(j) - wl(k));
                            at = k;
                        }
                        if (seen[j] == 0) {
                            seen[j] = 1;
                            q.push(j);
                        }
                    }
                }
                if (tilt > kLakeTiltM) {
                    add("lago inclinado", static_cast<int>(at % static_cast<std::size_t>(res_)),
                        static_cast<int>(at / static_cast<std::size_t>(res_)), tilt);
                }
            }
        }
    }

    void rivers() {
        defect("rio sin receptora");
        defect("rio a seco");
        defect("rio cuesta arriba");
        defect("lamina plegada");
        for (int z = 2; z < res_ - 2; ++z) {
            for (int x = 2; x < res_ - 2; ++x) {
                const std::size_t i = idx(x, z);
                if (axis_[i] == 0) {
                    continue;
                }
                ++report_.axis_cells;
                const std::size_t r = receiver(x, z);
                if (r == i && tied(x, z)) {
                    continue;
                }
                if (r == i || (!wet(r) && !sea(r))) {
                    add(r == i ? "rio sin receptora" : "rio a seco", x, z, h(i));
                    continue;
                }
                if (wet(r) && wl(r) - wl(i) > kUphillM) {
                    add("rio cuesta arriba", x, z, wl(r) - wl(i));
                }
                fold(x, z, r);
            }
        }
    }

    // Lámina plegada: a los dos lados del eje, en perpendicular a la corriente,
    // el agua debería estar a la cota del eje.
    void fold(int x, int z, std::size_t r) {
        const std::size_t i = idx(x, z);
        const int dx = static_cast<int>(r % static_cast<std::size_t>(res_)) - x;
        const int dz = static_cast<int>(r / static_cast<std::size_t>(res_)) - z;
        float worst = 0.0f;
        for (const int side : {1, -1}) {
            const std::size_t j = idx(x - dz * side, z + dx * side);
            if (river(j) && axis_[j] == 0) {
                worst = std::max(worst, std::abs(wl(j) - wl(i)));
            }
        }
        // En diagonal, la vecina cae hasta una celda más arriba o más abajo del
        // eje: esa diferencia es la de la propia corriente.
        worst -= std::abs(wl(i) - (wet(r) ? wl(r) : wl(i)));
        if (worst > kFoldM) {
            add("lamina plegada", x, z, worst);
        }
    }

    const terrain::TerrainData& d_;
    const terrain::WorldRecipe recipe_ = terrain::recipe_for(d_.config.world);
    int res_;
    std::vector<std::uint8_t> axis_;
    Report report_;
};

} // namespace

const Defect& Report::at(const std::string& name) const {
    for (const Defect& d : defects) {
        if (d.name == name) {
            return d;
        }
    }
    throw std::out_of_range(name);
}

Report run(const terrain::TerrainData& data) { return Audit(data).run(); }

void views(const terrain::TerrainData& data, int count) {
    const auto& hf = data.height;
    const auto& hy = data.hydrology;
    const int res = hf.resolution();
    const float side = static_cast<float>(res) / 1024.0f;
    const float min_flow = 2.0f * data.config.river_flow_threshold * side * side;
    std::vector<std::size_t> axis;
    for (std::size_t i = 0; i < hy.flow.size(); ++i) {
        const int x = static_cast<int>(i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(res));
        if (hy.flow[i] >= min_flow && !std::isnan(hy.water_level[i]) && hy.lake[i] == 0
            && hy.water_level[i] > data.config.sea_level + 0.5f && std::min(x, z) > 60
            && std::max(x, z) < res - 60) {
            axis.push_back(i);
        }
    }
    std::ranges::sort(axis, [&](std::size_t a, std::size_t b) { return hy.flow[a] < hy.flow[b]; });
    for (int n = 0; n < count && !axis.empty(); ++n) {
        const std::size_t i = axis[(axis.size() - 1) * static_cast<std::size_t>(2 * n + 1)
                                   / static_cast<std::size_t>(2 * count)];
        const int x = static_cast<int>(i % static_cast<std::size_t>(res));
        const int z = static_cast<int>(i / static_cast<std::size_t>(res));
        std::size_t to = i; // cauce de más caudal a unas 12 celdas: aguas abajo
        for (int dz = -12; dz <= 12; ++dz) {
            for (int dx = -12; dx <= 12; ++dx) {
                const std::size_t j = static_cast<std::size_t>(z + dz) * static_cast<std::size_t>(res)
                                    + static_cast<std::size_t>(x + dx);
                if (std::max(std::abs(dx), std::abs(dz)) == 12 && hy.flow[j] > hy.flow[i]
                    && (to == i || hy.flow[j] < hy.flow[to])) {
                    to = j;
                }
            }
        }
        const float dx = hf.world_x(static_cast<int>(to % static_cast<std::size_t>(res))) - hf.world_x(x);
        const float dz = hf.world_z(static_cast<int>(to / static_cast<std::size_t>(res))) - hf.world_z(z);
        const float len = std::max(std::hypot(dx, dz), 1.0f);
        std::printf("VISTA r%d %.0f %.0f %.0f -22 9\n", n, hf.world_x(x) - 12.0f * dx / len,
                    hf.world_z(z) - 12.0f * dz / len, std::atan2(dz, dx) * 57.29578f);
    }
}

void dump(const terrain::TerrainData& data, float x_m, float z_m, int radius) {
    const auto& hf = data.height;
    const int res = hf.resolution();
    const auto to_cell = [&](float w) {
        return std::clamp(static_cast<int>(std::lround((w + 0.5f * hf.size()) / hf.cell_size())),
                          radius, res - 1 - radius);
    };
    const int cx = to_cell(x_m);
    const int cz = to_cell(z_m);
    std::printf("-- (%.0f, %.0f): cota | lamina (L lago, 2 cascada) | caudal\n", x_m, z_m);
    for (int z = cz - radius; z <= cz + radius; ++z) {
        const auto each = [&](auto&& cell) {
            for (int x = cx - radius; x <= cx + radius; ++x) {
                cell(static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                     + static_cast<std::size_t>(x));
            }
            std::printf(" | ");
        };
        each([&](std::size_t i) { std::printf("%6.0f", hf.data()[i]); });
        each([&](std::size_t i) {
            const float wl = data.hydrology.water_level[i];
            if (std::isnan(wl)) {
                std::printf("     .");
            } else {
                std::printf("%5.0f%c", wl, data.hydrology.lake[i] ? 'L'
                                           : data.hydrology.whitewater[i] == 2 ? '2' : ' ');
            }
        });
        each([&](std::size_t i) { std::printf("%7.0f", data.hydrology.flow[i]); });
        std::printf("\n");
    }
}

void print(const std::string& world, const Report& r) {
    std::printf("== %s: %zu celdas de rio, %zu de eje\n", world.c_str(), r.river_cells,
                r.axis_cells);
    for (const Defect& d : r.defects) {
        if (d.cells > 0) {
            std::printf("   %-18s %7zu  peor %8.2f en (%.0f, %.0f)\n", d.name.c_str(), d.cells,
                        d.worst, d.x_m, d.z_m);
        }
    }
}

} // namespace audit
