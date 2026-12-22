// Reparto de bandadas: la aptitud de cada celda sale de los campos simulados
// (bioma, bosque, agua dulce, oleaje, calado, insolación), el número de
// bandadas de la superficie apta y la ruta, del relieve que tiene debajo.

#include "fauna/flocks.h"

#include "fauna/random.h"
#include "terrain/world_recipe.h"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace fauna {

namespace {

using terrain::Biome;

// Reparto de una especie: bandadas por km² de hábitat pleno, separación
// mínima entre sus centros, tamaño y tope de bandadas.
struct Settlement {
    float per_km2;
    float spacing_m;
    int min_count;
    int max_count;
    int max_flocks;
};

constexpr Settlement settlement(Species s) {
    switch (s) {
        case Species::Macaw: return {0.80f, 350.0f, 2, 12, 60};
        case Species::Vulture: return {0.22f, 900.0f, 4, 9, 24};
        case Species::Heron: return {14.0f, 260.0f, 2, 6, 44};
        case Species::Gull: return {10.0f, 260.0f, 6, 16, 32};
        case Species::Shearwater: return {0.45f, 700.0f, 6, 16, 20};
        case Species::Morpho: break;
    }
    return {0.0f, 0.0f, 0, 0, 0};
}

enum Key : std::uint32_t {
    kSite = 200, kCount, kRadius, kHeading, kLobe2, kLobe3, kLobePhase2, kLobePhase3, kStart,
};

// Margen al borde del dominio que deja libre cualquier ruta.
constexpr float kBorderM = 40.0f;
// Pendiente máxima de la ruta: el ave empieza a subir antes de la ladera.
constexpr float kMaxClimb = 0.30f;

float macaw_affinity(const HabitatCell& c) {
    const float biome = c.biome == Biome::Rainforest ? 1.0f
                      : c.biome == Biome::TropicalDry ? 0.5f : 0.0f;
    return biome * std::clamp((c.forest - 0.2f) / 0.5f, 0.0f, 1.0f);
}

// Zopilote de tierras cálidas; la térmica nace en suelo soleado, no sobre agua.
float vulture_affinity(const HabitatCell& c) {
    float biome = 0.0f;
    switch (c.biome) {
        case Biome::Rainforest:
        case Biome::TropicalDry:
        case Biome::Savanna: biome = 1.0f; break;
        case Biome::Woodland: biome = 0.4f; break;
        default: break;
    }
    return c.fresh > 0.1f || c.sea_depth_m > 0.0f ? 0.0f : biome * c.sun;
}

// Lámina ancha: entre copas pegadas al agua no hay pasillo de vuelo.
float heron_affinity(const HabitatCell& c, float clearance_m) {
    const float open = std::clamp((clearance_m - 14.0f) / 20.0f, 0.0f, 1.0f);
    switch (c.biome) {
        case Biome::Rainforest:
        case Biome::Wetland:
        case Biome::TropicalDry:
        case Biome::Savanna: return open;
        case Biome::Mediterranean:
        case Biome::Woodland:
        case Biome::TemperateForest: return 0.4f * open;
        default: return 0.0f;
    }
}

// Línea de costa: tierra baja o acantilado batidos por el oleaje.
float gull_affinity(const HabitatGrid& h, int x, int z) {
    const HabitatCell& c = h.at(x, z);
    if (c.wave <= 0.05f || x == 0 || z == 0 || x + 1 == h.resolution() || z + 1 == h.resolution()) {
        return 0.0f;
    }
    const bool shore = h.at(x - 1, z).sea_depth_m > 0.0f || h.at(x + 1, z).sea_depth_m > 0.0f
                    || h.at(x, z - 1).sea_depth_m > 0.0f || h.at(x, z + 1).sea_depth_m > 0.0f;
    return shore ? 0.35f + 0.65f * c.wave : 0.0f;
}

// Mar abierto: calado franco, lejos del fondo litoral.
float shearwater_affinity(const HabitatCell& c) {
    return std::clamp((c.sea_depth_m - 10.0f) / 25.0f, 0.0f, 1.0f);
}

float affinity(Species s, const HabitatGrid& h, int x, int z) {
    const HabitatCell& c = h.at(x, z);
    switch (s) {
        case Species::Macaw: return macaw_affinity(c);
        case Species::Vulture: return vulture_affinity(c);
        case Species::Heron:
            return heron_affinity(c, h.fresh_clearance()[h.index(x, z)]);
        case Species::Gull: return gull_affinity(h, x, z);
        case Species::Shearwater: return shearwater_affinity(c);
        case Species::Morpho: break;
    }
    return 0.0f;
}

struct Site {
    float key;
    int x;
    int z;
};

// Celdas aptas en orden de sorteo ponderado (carrera de exponenciales: la
// probabilidad de ir antes es proporcional a la aptitud) y la superficie
// equivalente de hábitat pleno (km²).
std::vector<Site> ranked_sites(Species s, const HabitatGrid& h, std::uint32_t seed,
                               float& habitat_km2) {
    std::vector<Site> sites;
    double total = 0.0;
    for (int z = 0; z < h.resolution(); ++z) {
        for (int x = 0; x < h.resolution(); ++x) {
            const float w = affinity(s, h, x, z);
            if (w <= 0.0f) {
                continue;
            }
            total += static_cast<double>(w);
            const float u = unit(seed, static_cast<std::uint32_t>(h.index(x, z)));
            sites.push_back({-std::log(1.0f - u) / w, x, z});
        }
    }
    std::sort(sites.begin(), sites.end(), [](const Site& a, const Site& b) {
        return a.key != b.key ? a.key < b.key : (a.z != b.z ? a.z < b.z : a.x < b.x);
    });
    const double cell_km = static_cast<double>(h.cell_size()) * 1e-3;
    habitat_km2 = static_cast<float>(total * cell_km * cell_km);
    return sites;
}

// Cota de cada punto de control: por encima del relieve y las copas de todos
// los tramos en los que influye, con la pendiente de subida limitada. Todos
// los pasos solo suben la ruta, así que la altura libre se conserva.
void lift_over_relief(std::vector<glm::vec3>& route, const HabitatGrid& h, float half_width_m,
                      float clearance_m) {
    const std::size_t n = route.size();
    std::vector<float> top(n);
    for (std::size_t i = 0; i < n; ++i) {
        const glm::vec3& next = route[(i + 1) % n];
        const float gap = glm::length(glm::vec2{next.x - route[i].x, next.z - route[i].z});
        // La curva corta las esquinas del polígono de control: algo más de
        // ancho que la formación, en proporción al tramo.
        const float reach = half_width_m + 0.12f * gap;
        const int discs = 1 + static_cast<int>(std::ceil(gap / std::max(reach, 1.0f)));
        top[i] = -1.0e9f;
        for (int k = 0; k <= discs; ++k) {
            const glm::vec3 q =
                route[i] + (next - route[i]) * (static_cast<float>(k) / static_cast<float>(discs));
            top[i] = std::max(top[i], h.max_top(q.x, q.z, reach));
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        // Tramos [i-2, i+2): los de la base cúbica del punto i.
        route[i].y = clearance_m + std::max({top[(i + n - 2) % n], top[(i + n - 1) % n], top[i],
                                             top[(i + 1) % n]});
    }
    const auto ease = [&](std::size_t from, std::size_t to) {
        const float gap = glm::length(glm::vec2{route[to].x - route[from].x,
                                                route[to].z - route[from].z});
        route[to].y = std::max(route[to].y, route[from].y - kMaxClimb * gap);
    };
    for (std::size_t k = 0; k < 2 * n; ++k) {
        ease(k % n, (k + 1) % n);
    }
    for (std::size_t k = 2 * n; k > 0; --k) {
        ease(k % n, (k - 1) % n);
    }
}

// Lazo irregular (círculo con dos armónicos) de radios `rx` a lo largo de
// `heading` y `rz` a través.
std::vector<glm::vec3> loop_route(const Flock& f, float rx, float rz, float heading,
                                  float step_m) {
    const float lobe2 = range(f.seed, kLobe2, 0.05f, 0.22f);
    const float lobe3 = range(f.seed, kLobe3, 0.03f, 0.10f);
    const float phase2 = range(f.seed, kLobePhase2, 0.0f, glm::two_pi<float>());
    const float phase3 = range(f.seed, kLobePhase3, 0.0f, glm::two_pi<float>());
    const float turn = unit(f.seed, kStart) < 0.5f ? 1.0f : -1.0f;
    const int n = std::clamp(static_cast<int>(glm::pi<float>() * (rx + rz) / step_m), 12, 160);
    std::vector<glm::vec3> route;
    route.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const float a = turn * glm::two_pi<float>() * static_cast<float>(i) / static_cast<float>(n);
        const float r = (1.0f + lobe2 * std::sin(2.0f * a + phase2)
                         + lobe3 * std::sin(3.0f * a + phase3)) / (1.0f + lobe2 + lobe3);
        const float u = rx * r * std::cos(a);
        const float v = rz * r * std::sin(a);
        route.push_back({f.center.x + u * std::cos(heading) - v * std::sin(heading), 0.0f,
                         f.center.z + u * std::sin(heading) + v * std::cos(heading)});
    }
    return route;
}

// Eje de un río o lago desde `p` en el sentido `heading`: en cada paso va
// hacia el punto del abanico con más agua alrededor, sin volver atrás.
std::vector<glm::vec2> trace_channel(const HabitatGrid& h, glm::vec2 p, float heading) {
    constexpr int kMaxSteps = 34;
    constexpr int kFan = 3; // rumbos a cada lado
    constexpr float kFanStepRad = 0.22f;
    const float step = 2.0f * h.cell_size();
    const float shallow = 1.2f * h.cell_size(); // menos agua que esto: fin
    std::vector<glm::vec2> line;
    for (int k = 0; k < kMaxSteps; ++k) {
        float best = 0.0f;
        float best_heading = heading;
        for (int j = -kFan; j <= kFan; ++j) {
            const float a = heading + kFanStepRad * static_cast<float>(j);
            const glm::vec2 q = p + step * glm::vec2{std::cos(a), std::sin(a)};
            if (std::max(std::abs(q.x), std::abs(q.y)) > h.half_size() - kBorderM) {
                continue;
            }
            const float open = std::min(h.clearance_at(q.x, q.y), 6.0f * h.cell_size());
            const float score = open < shallow
                                    ? 0.0f
                                    : open * (1.0f - 0.10f * static_cast<float>(std::abs(j)));
            if (score > best) {
                best = score;
                best_heading = a;
            }
        }
        if (best <= 0.0f) {
            break;
        }
        heading = best_heading;
        p += step * glm::vec2{std::cos(heading), std::sin(heading)};
        line.push_back(p);
    }
    return line;
}

// Centra la línea en el agua (sube por el gradiente de la distancia a la
// orilla) y la suaviza: el rastreo voraz zigzaguea de orilla a orilla.
void center_channel(std::vector<glm::vec2>& line, const HabitatGrid& h) {
    constexpr int kPasses = 14;
    const float d = h.cell_size();
    for (int pass = 0; pass < kPasses; ++pass) {
        const std::vector<glm::vec2> prev = line;
        for (std::size_t i = 1; i + 1 < line.size(); ++i) {
            const glm::vec2 p = prev[i];
            const glm::vec2 slope{h.clearance_at(p.x + d, p.y) - h.clearance_at(p.x - d, p.y),
                                  h.clearance_at(p.x, p.y + d) - h.clearance_at(p.x, p.y - d)};
            const glm::vec2 mean = 0.5f * (prev[i - 1] + prev[i + 1]);
            line[i] = glm::mix(p, mean, 0.5f) + 0.15f * slope;
        }
    }
}

// Tramo del agua que pasa por `start`, en los dos sentidos.
std::vector<glm::vec2> channel_axis(const HabitatGrid& h, const glm::vec2& start) {
    constexpr int kHeadings = 12;
    float heading = 0.0f;
    std::size_t longest = 0;
    for (int k = 0; k < kHeadings; ++k) {
        const float a = glm::two_pi<float>() * static_cast<float>(k) / kHeadings;
        const std::size_t reach = trace_channel(h, start, a).size();
        if (reach > longest) {
            longest = reach;
            heading = a;
        }
    }
    std::vector<glm::vec2> line = trace_channel(h, start, heading + glm::pi<float>());
    std::reverse(line.begin(), line.end());
    line.push_back(start);
    const std::vector<glm::vec2> ahead = trace_channel(h, start, heading);
    line.insert(line.end(), ahead.begin(), ahead.end());
    center_channel(line, h);
    return line;
}

// Ida y vuelta por el eje del agua, cada sentido por su lado del cauce.
std::vector<glm::vec3> channel_route(const HabitatGrid& h, const Flock& f) {
    constexpr std::size_t kMinPoints = 9;
    const std::vector<glm::vec2> line = channel_axis(h, {f.center.x, f.center.z});
    const std::size_t n = line.size();
    if (n < kMinPoints) {
        return {};
    }
    std::vector<glm::vec3> route;
    route.reserve(2 * n);
    const auto lane = [&](std::size_t i, float side) {
        const glm::vec2 along = line[std::min(i + 1, n - 1)] - line[i > 0 ? i - 1 : 0];
        const glm::vec2 d = along / std::max(glm::length(along), 1e-3f);
        const float off =
            side * std::clamp(0.35f * h.clearance_at(line[i].x, line[i].y), 6.0f, 22.0f);
        return glm::vec3{line[i].x - d.y * off, 0.0f, line[i].y + d.x * off};
    };
    for (std::size_t i = 0; i < n; ++i) {
        route.push_back(lane(i, 1.0f));
    }
    for (std::size_t i = n; i > 0; --i) {
        route.push_back(lane(i - 1, -1.0f));
    }
    return route;
}

// Tangente de la costa: perpendicular al vector de la tierra al mar.
float shore_heading(const HabitatGrid& h, int x, int z) {
    const int reach = static_cast<int>(120.0f / h.cell_size());
    glm::vec2 to_sea{0.0f};
    for (int dz = -reach; dz <= reach; ++dz) {
        for (int dx = -reach; dx <= reach; ++dx) {
            const int nx = std::clamp(x + dx, 0, h.resolution() - 1);
            const int nz = std::clamp(z + dz, 0, h.resolution() - 1);
            const float side = h.at(nx, nz).sea_depth_m > 0.0f ? 1.0f : -1.0f;
            to_sea += side * glm::vec2{static_cast<float>(dx), static_cast<float>(dz)};
        }
    }
    return std::atan2(to_sea.x, -to_sea.y);
}

bool inside_domain(const glm::vec3& c, float radius, const HabitatGrid& h) {
    return std::max(std::abs(c.x), std::abs(c.z)) + radius < h.half_size() - kBorderM;
}

// Ruta sobre el relieve y esfera envolvente (la formación añade `margin_m`).
bool finish_route(Flock& f, std::vector<glm::vec3> route, const HabitatGrid& h, float half_width,
                  float clearance, float margin_m) {
    if (route.empty()) {
        return false;
    }
    lift_over_relief(route, h, half_width, clearance);
    glm::vec3 lo = route.front();
    glm::vec3 hi = route.front();
    for (const glm::vec3& p : route) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    f.center = 0.5f * (lo + hi);
    f.radius = 0.5f * glm::length(hi - lo) + margin_m;
    f.path = FlightPath(std::move(route));
    return !f.path.empty();
}

bool plan_thermal(Flock& f, const HabitatGrid& h) {
    constexpr float kFloorM = 80.0f; // sobre el máximo local de copas y relieve
    f.spread_m = range(f.seed, kRadius, 32.0f, 62.0f);
    const float reach = 1.6f * f.spread_m; // giro más deriva de la columna
    if (!inside_domain(f.center, reach, h)) {
        return false;
    }
    f.base_y = h.max_top(f.center.x, f.center.z, reach) + kFloorM;
    f.center.y = f.base_y + 64.0f;
    f.radius = std::hypot(reach, 66.0f);
    return true;
}

bool plan(Flock& f, const HabitatGrid& h, const Site& site) {
    const float size_cap = 0.22f * h.half_size();
    const float heading = range(f.seed, kHeading, 0.0f, glm::two_pi<float>());
    if (f.species == Species::Vulture) {
        return plan_thermal(f, h);
    }
    if (f.species == Species::Heron) {
        return finish_route(f, channel_route(h, f), h, 3.0f, 2.0f, 10.0f);
    }
    if (f.species == Species::Macaw) {
        const float r = std::min(range(f.seed, kRadius, 300.0f, 650.0f), size_cap);
        return inside_domain(f.center, r, h)
            && finish_route(f, loop_route(f, r, 0.7f * r, heading, 60.0f), h, 18.0f, 5.0f, 25.0f);
    }
    if (f.species == Species::Gull) {
        const float r = std::min(range(f.seed, kRadius, 90.0f, 170.0f), size_cap);
        return inside_domain(f.center, r, h)
            && finish_route(f, loop_route(f, r, 0.45f * r, shore_heading(h, site.x, site.z), 22.0f),
                            h, 16.0f, 3.0f, 30.0f);
    }
    const float r = std::min(range(f.seed, kRadius, 260.0f, 520.0f), size_cap);
    return inside_domain(f.center, r, h)
        && finish_route(f, loop_route(f, r, 0.6f * r, heading, 60.0f), h, 20.0f, 1.8f, 32.0f);
}

int flock_size(const Settlement& s, Species species, std::uint32_t seed) {
    // Sesgo hacia grupos pequeños; los guacamayos, siempre en parejas.
    const float u = unit(seed, kCount);
    const int n = s.min_count
                + static_cast<int>(u * u * static_cast<float>(s.max_count - s.min_count) + 0.5f);
    return species == Species::Macaw ? std::max(2, n / 2 * 2) : n;
}

// Añade las bandadas de una especie sin pasar de `budget` individuos.
void settle(Species species, const HabitatGrid& h, std::uint32_t world_seed, int& budget,
            std::vector<Flock>& out) {
    // Celdas aptas que se prueban por bandada buscada: muchas no dan ruta
    // (borde del dominio, charca demasiado corta).
    constexpr int kTriesPerFlock = 40;
    const Settlement cfg = settlement(species);
    const std::uint32_t seed = mix(world_seed, 0x46415500u + static_cast<std::uint32_t>(species));
    float km2 = 0.0f;
    const std::vector<Site> sites = ranked_sites(species, h, seed, km2);
    const int wanted = std::min(static_cast<int>(std::ceil(km2 * cfg.per_km2)), cfg.max_flocks);
    int tries = kTriesPerFlock * wanted;
    std::vector<glm::vec2> taken;
    for (const Site& site : sites) {
        if (static_cast<int>(taken.size()) >= wanted) {
            return;
        }
        const glm::vec2 p{h.center(site.x), h.center(site.z)};
        const bool crowded = std::any_of(taken.begin(), taken.end(), [&](const glm::vec2& q) {
            return glm::length(p - q) < cfg.spacing_m;
        });
        if (crowded) {
            continue;
        }
        Flock f;
        f.species = species;
        f.seed = mix(seed, kSite + static_cast<std::uint32_t>(h.index(site.x, site.z)));
        f.count = flock_size(cfg, species, f.seed);
        f.center = {p.x, 0.0f, p.y};
        if (f.count > budget || tries-- <= 0) {
            return;
        }
        if (plan(f, h, site)) {
            taken.push_back(p);
            budget -= f.count;
            out.push_back(std::move(f));
        }
    }
}

} // namespace

std::vector<Flock> place_flocks(const terrain::TerrainData& data, const HabitatGrid& habitat) {
    std::vector<Flock> flocks;
    const terrain::WorldRecipe recipe = terrain::recipe_for(data.config.world);
    if (!recipe.has_life) {
        return flocks;
    }
    int budget = kMaxIndividuals;
    for (const Species s : {Species::Macaw, Species::Vulture, Species::Heron}) {
        settle(s, habitat, data.config.seed, budget, flocks);
    }
    if (recipe.has_ocean) {
        settle(Species::Gull, habitat, data.config.seed, budget, flocks);
        settle(Species::Shearwater, habitat, data.config.seed, budget, flocks);
    }
    return flocks;
}

} // namespace fauna
