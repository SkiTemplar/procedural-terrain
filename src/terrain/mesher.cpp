#include "terrain/mesher.h"

#include "terrain/river_ribbon.h"
#include "terrain/water_flow.h"
#include "terrain/water_surface.h"
#include "terrain/world_recipe.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace terrain {

glm::vec3 material_color(Material m) {
    switch (m) {
        case Material::Seabed: return {0.55f, 0.53f, 0.38f};
        case Material::Sand: return {0.86f, 0.79f, 0.58f};
        case Material::Grass: return {0.42f, 0.62f, 0.28f};
        case Material::Forest: return {0.24f, 0.45f, 0.20f};
        case Material::Rock: return {0.49f, 0.46f, 0.43f};
        case Material::Snow: return {0.93f, 0.94f, 0.96f};
        case Material::RiverBed: return {0.56f, 0.53f, 0.43f};
        case Material::LakeBed: return {0.42f, 0.42f, 0.32f};
        case Material::Gravel: return {0.58f, 0.55f, 0.50f};
        case Material::Marsh: return {0.45f, 0.49f, 0.30f};
    }
    return {1.0f, 0.0f, 1.0f};
}

float hash01(int x, int z) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u
                    + static_cast<std::uint32_t>(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

float value_noise(float x, float z) {
    const float fx = std::floor(x);
    const float fz = std::floor(z);
    const int xi = static_cast<int>(fx);
    const int zi = static_cast<int>(fz);
    float tx = x - fx;
    float tz = z - fz;
    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = hash01(xi, zi);
    const float b = hash01(xi + 1, zi);
    const float c = hash01(xi, zi + 1);
    const float d = hash01(xi + 1, zi + 1);
    return glm::mix(glm::mix(a, b, tx), glm::mix(c, d, tx), tz);
}

namespace {

// Pendiente máxima de la normal de lámina: por encima solo hay cascadas, que
// ya pinta la espuma; acota el vuelco de las celdas de orilla hundidas.
constexpr float kMaxSurfaceSlope = 0.35f;

// Altura de lámina de la muestra (x, z) o la de (cx, cz) si está fuera del
// dominio o la malla no la usa (NaN): diferencia lateral en la orilla.
float surface_y_or(const WaterSurface& s, int x, int z, int cx, int cz) {
    if (x < 0 || z < 0 || x >= s.res || z >= s.res) {
        return s.vertex_y[static_cast<size_t>(cz) * s.res + cx];
    }
    const float y = s.vertex_y[static_cast<size_t>(z) * s.res + x];
    return std::isnan(y) ? s.vertex_y[static_cast<size_t>(cz) * s.res + cx] : y;
}

// Normal SUAVE de la lámina por diferencias centrales de su altura (la de la
// malla). Interpolada por vértice sustituye a la normal de cara dFdx/dFdy,
// cuyo salto entre triángulos vecinos dibujaba un damero en el reflejo.
glm::vec3 surface_normal(const WaterSurface& s, int x, int z, float cell) {
    const float dx = surface_y_or(s, x + 1, z, x, z) - surface_y_or(s, x - 1, z, x, z);
    const float dz = surface_y_or(s, x, z + 1, x, z) - surface_y_or(s, x, z - 1, x, z);
    glm::vec2 slope{dx / (2.0f * cell), dz / (2.0f * cell)};
    const float len = glm::length(slope);
    if (len > kMaxSurfaceSlope) {
        slope *= kMaxSurfaceSlope / len;
    }
    return glm::normalize(glm::vec3{-slope.x, 1.0f, -slope.y});
}

// Lámina del río SIN ESCALERA: la hidrología fija el nivel por celda y en los
// tramos de poca pendiente (llanura, boca) baja a saltos de ~0.5 m cada pocas
// celdas; la malla los dibujaba como peldaños alineados con la rejilla. Media
// 3×3 en kRiverSmoothPasses pasadas entre los vértices MOJADOS del cauce
// (lámina definida, sin lagos ni remanso a cota de mar), acotada a
// kRiverMinDepthM sobre el lecho. Los vértices de orilla siguen enterrados.
constexpr int kRiverSmoothPasses = 3;
constexpr float kRiverMinDepthM = 0.03f;

bool smoothable_river_vertex(const TerrainData& data, const WaterSurface& s, size_t i) {
    return !std::isnan(data.hydrology.water_level[i]) && !data.hydrology.lake[i]
        && !std::isnan(s.vertex_y[i]) && s.vertex_y[i] > data.config.sea_level + 0.05f;
}

float river_neighbourhood_mean(const TerrainData& data, const WaterSurface& s,
                               const std::vector<float>& y, int x, int z) {
    float sum = 0.0f;
    int count = 0;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int nx = x + dx;
            const int nz = z + dz;
            if (nx < 0 || nz < 0 || nx >= s.res || nz >= s.res) {
                continue;
            }
            const size_t j = static_cast<size_t>(nz) * s.res + nx;
            if (smoothable_river_vertex(data, s, j)) {
                sum += y[j];
                ++count;
            }
        }
    }
    return sum / static_cast<float>(std::max(count, 1));
}

// Las esquinas 00 y 11 del quad (x, z) tienen lámina y la otra pareja no
// entera: la diagonal del quad debe unirlas.
bool wet_diagonal_00_11(const TerrainData& data, int x, int z) {
    const int res = data.height.resolution();
    const auto wet = [&](int dx, int dz) {
        return !std::isnan(data.hydrology.water_level[static_cast<size_t>(z + dz) * res + (x + dx)]);
    };
    return wet(0, 0) && wet(1, 1) && !(wet(1, 0) && wet(0, 1));
}

std::vector<float> smooth_river_surface(const TerrainData& data, const WaterSurface& s) {
    std::vector<float> y = s.vertex_y;
    if (data.hydrology.lake.size() != y.size()) {
        return y;
    }
    for (int pass = 0; pass < kRiverSmoothPasses; ++pass) {
        std::vector<float> next = y;
        for (int z = 0; z < s.res; ++z) {
            for (int x = 0; x < s.res; ++x) {
                const size_t i = static_cast<size_t>(z) * s.res + x;
                if (!smoothable_river_vertex(data, s, i)) {
                    continue;
                }
                const float bed = data.height.at(x, z) + kRiverMinDepthM;
                next[i] = std::max(river_neighbourhood_mean(data, s, y, x, z), bed);
            }
        }
        y = std::move(next);
    }
    return y;
}

} // namespace

std::optional<render::Mesh> build_water_mesh(const TerrainData& data) {
    const auto& hf = data.height;
    const int res = hf.resolution();
    const auto sample_index = [res](int x, int z) {
        return static_cast<size_t>(z) * static_cast<size_t>(res) + static_cast<size_t>(x);
    };

    // Alturas y cobertura de la lámina (terrain/water_surface): la misma
    // geometría que recorta el plano del mar, así que no quedan huecos.
    // La cobertura es la misma; solo la altura de los vértices mojados del
    // cauce se alisa (smooth_river_surface).
    WaterSurface surface = compute_water_surface(data);
    surface.vertex_y = smooth_river_surface(data, surface);

    // C4-W3 (auditoría 2026-10 #1): CORRIENTE por vértice en m/s — dirección
    // del eje del cauce suavizada a lo largo del río y módulo de Manning
    // (terrain/water_flow). Los lagos y las orillas sin lámina llevan v = 0.
    // El shader advecta el rizado con este vector (flow map de dos fases),
    // sin depender de la posición absoluta.
    const RiverFlowField flow = compute_river_flow(data);
    // T3: eje suavizado y semiancho de la lámina (terrain/river_ribbon).
    const RiverRibbon ribbon = compute_river_ribbon(data);

    // Malla indexada con vértices compartidos entre celdas vecinas (~4x menos
    // memoria y ancho de banda que un quad suelto por celda).
    constexpr std::uint32_t kNoVertex = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> vertex_of(static_cast<size_t>(res) * res, kNoVertex);
    std::vector<render::Vertex> vertices;
    std::vector<std::uint32_t> indices;

    const auto get_or_create = [&](int x, int z) {
        const size_t i = sample_index(x, z);
        if (vertex_of[i] != kNoVertex) {
            return vertex_of[i];
        }
        const float y = surface.vertex_y[i];
        vertex_of[i] = static_cast<std::uint32_t>(vertices.size());
        // C4-W1: PROFUNDIDAD REAL por vértice (lámina − lecho) en normal.y —
        // el canal normal está libre en el agua. El shader la usa para el
        // color Beer-Lambert: orillas someras claras, pozas y ejes oscuros.
        // Sin ruido: es el calado físico del cauce tallado.
        const float depth = std::max(0.0f, y - hf.at(x, z));
        const glm::vec2 vel = flow.at(i);
        // light.x lleva la marca de whitewater de la hidrología (0 = agua
        // tranquila, 0.5 = rápidos, 1 = cascada) para la espuma del shader;
        // light.y = semiancho de la cinta de río (0 = lámina entera: lagos,
        // remanso).
        const float ww =
            static_cast<float>(data.hydrology.whitewater[i]) * 0.5f;
        // color = (n.x, desvío lateral al eje, n.z) de la normal suave de la
        // lámina (n.y se reconstruye: el agua no lleva tinte, su color sale
        // de la óptica del shader).
        const glm::vec3 n = surface_normal(surface, x, z, hf.cell_size());
        vertices.push_back({{hf.world_x(x), y, hf.world_z(z)},
                            {n.x, ribbon.lateral_m[i], n.z},
                            {vel.x, depth, vel.y},
                            {ww, ribbon.half_width_m[i]}});
        return vertex_of[i];
    };

    for (int z = 0; z < res - 1; ++z) {
        for (int x = 0; x < res - 1; ++x) {
            if (!surface.quad_covered[surface.quad_index(x, z)]) {
                continue;
            }
            const std::uint32_t v00 = get_or_create(x, z);
            const std::uint32_t v10 = get_or_create(x + 1, z);
            const std::uint32_t v01 = get_or_create(x, z + 1);
            const std::uint32_t v11 = get_or_create(x + 1, z + 1);
            // Un cauce de una celda que avanza en diagonal (paso D8) moja
            // dos esquinas opuestas del quad: con la diagonal fija 01-10, cada
            // esquina mojada quedaba sola en su triángulo y el río era un
            // rosario de rombos. La diagonal une las dos esquinas mojadas.
            if (wet_diagonal_00_11(data, x, z)) {
                indices.insert(indices.end(), {v00, v01, v11, v00, v11, v10});
            } else {
                indices.insert(indices.end(), {v00, v01, v10, v10, v01, v11});
            }
        }
    }

    if (indices.empty()) {
        return std::nullopt;
    }
    return render::Mesh{vertices, indices};
}

namespace {

// Contorno de la rejilla del mar (índices de vértice) en sentido único,
// empezando en la esquina (0, 0): 4·kRes vértices sin repetir.
std::vector<std::uint32_t> sea_grid_border(int res) {
    std::vector<std::uint32_t> border;
    border.reserve(static_cast<size_t>(4 * res));
    const auto at = [res](int x, int z) {
        return static_cast<std::uint32_t>(z * (res + 1) + x);
    };
    for (int x = 0; x < res; ++x) border.push_back(at(x, 0));
    for (int z = 0; z < res; ++z) border.push_back(at(res, z));
    for (int x = res; x > 0; --x) border.push_back(at(x, res));
    for (int z = res; z > 0; --z) border.push_back(at(0, z));
    return border;
}

// FALDÓN HASTA EL HORIZONTE: un anillo de quads une el contorno de la
// rejilla con un círculo de kSeaHorizonRadiusM. La Tierra plana del mundo no
// tiene horizonte geométrico; a esa distancia la niebla con altura ya ha
// saturado al color del cielo desde cualquier altitud de vuelo, así que el
// mar se funde en la bruma sin borde recto. El render lo dibuja con depth
// clamp (el anillo queda más allá del plano lejano de la cámara).
void append_sea_skirt(std::vector<render::Vertex>& vertices,
                      std::vector<std::uint32_t>& indices, int res, float sea_level) {
    const std::vector<std::uint32_t> border = sea_grid_border(res);
    const auto first_outer = static_cast<std::uint32_t>(vertices.size());
    for (const std::uint32_t b : border) {
        const glm::vec3 p = vertices[b].position;
        const glm::vec2 dir = glm::normalize(glm::vec2{p.x, p.z});
        vertices.push_back({{dir.x * kSeaHorizonRadiusM, sea_level,
                             dir.y * kSeaHorizonRadiusM},
                            {0.0f, 1.0f, 0.0f}});
    }
    const auto n = static_cast<std::uint32_t>(border.size());
    for (std::uint32_t k = 0; k < n; ++k) {
        const std::uint32_t k1 = (k + 1) % n;
        const std::uint32_t a = border[k], b = border[k1];
        const std::uint32_t c = first_outer + k1, d = first_outer + k;
        // Mismo sentido de giro que la rejilla (normal geométrica +y).
        const glm::vec3 e1 = vertices[b].position - vertices[a].position;
        const glm::vec3 e2 = vertices[d].position - vertices[a].position;
        if (glm::cross(e1, e2).y < 0.0f) {
            indices.insert(indices.end(), {a, d, b, b, d, c});
        } else {
            indices.insert(indices.end(), {a, b, d, b, c, d});
        }
    }
}

} // namespace

render::Mesh build_sea_plane(float island_size_m, float sea_level) {
    const float half = sea_plane_half(island_size_m);

    // Subdividido (las olas son de normal por píxel, pero la rejilla acota el
    // tamaño de los triángulos que recorta el plano cercano). El color del
    // vértice es la normal de reposo de la lámina (+y), como en los ríos.
    constexpr int kRes = kSeaPlaneRes;
    std::vector<render::Vertex> vertices;
    vertices.reserve((kRes + 1) * (kRes + 1) + 4 * kRes);
    for (int z = 0; z <= kRes; ++z) {
        for (int x = 0; x <= kRes; ++x) {
            const float wx = -half + 2.0f * half * static_cast<float>(x) / kRes;
            const float wz = -half + 2.0f * half * static_cast<float>(z) / kRes;
            vertices.push_back({{wx, sea_level, wz}, {0.0f, 1.0f, 0.0f}});
        }
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(kRes * kRes * 6 + 4 * kRes * 6);
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            const auto tl = static_cast<std::uint32_t>(z * (kRes + 1) + x);
            const auto tr = tl + 1;
            const auto bl = tl + kRes + 1;
            const auto br = bl + 1;
            indices.insert(indices.end(), {tl, bl, tr, tr, bl, br});
        }
    }
    append_sea_skirt(vertices, indices, kRes, sea_level);
    return render::Mesh{vertices, indices};
}

std::optional<render::Mesh> build_shore_sheet(const TerrainData& data) {
    if (!recipe_for(data.config.world).has_ocean || data.wave_energy.empty()) {
        return std::nullopt;
    }
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    const float sea = data.config.sea_level;
    const auto index = [res](int x, int z) {
        return static_cast<size_t>(z) * static_cast<size_t>(res) + static_cast<size_t>(x);
    };
    // Muestra de la franja: playa o roca de la banda litoral entre poco bajo
    // el mar y el remonte máximo posible.
    const auto in_band = [&](int x, int z) {
        const size_t i = index(x, z);
        const float rel = hf.data()[i] - sea;
        return data.wave_energy[i] > kShoreSheetMinEnergy && rel > -kShoreSheetBelowM
            && rel < kShoreSheetTopM;
    };
    constexpr std::uint32_t kNoVertex = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> vertex_of(static_cast<size_t>(res) * res, kNoVertex);
    std::vector<render::Vertex> vertices;
    std::vector<std::uint32_t> indices;
    const auto get_or_create = [&](int x, int z) {
        const size_t i = index(x, z);
        if (vertex_of[i] == kNoVertex) {
            vertex_of[i] = static_cast<std::uint32_t>(vertices.size());
            vertices.push_back({{hf.world_x(x), hf.data()[i] + kShoreSheetLiftM, hf.world_z(z)},
                                {0.0f, 1.0f, 0.0f},
                                {0.0f, 0.0f, 0.0f},
                                {0.0f, 0.0f}});
        }
        return vertex_of[i];
    };
    for (int z = 0; z < res - 1; ++z) {
        for (int x = 0; x < res - 1; ++x) {
            if (!in_band(x, z) && !in_band(x + 1, z) && !in_band(x, z + 1)
                && !in_band(x + 1, z + 1)) {
                continue;
            }
            const std::uint32_t v00 = get_or_create(x, z);
            const std::uint32_t v10 = get_or_create(x + 1, z);
            const std::uint32_t v01 = get_or_create(x, z + 1);
            const std::uint32_t v11 = get_or_create(x + 1, z + 1);
            indices.insert(indices.end(), {v00, v01, v10, v10, v01, v11});
        }
    }
    if (indices.empty()) {
        return std::nullopt;
    }
    return render::Mesh{vertices, indices};
}

std::optional<render::Mesh> build_domain_plinth(const TerrainData& data) {
    // Una isla no tiene zócalo: el mar la rodea. Un recorte de costa (océano
    // con margen simulado) sí: la tierra llega al borde del dominio.
    const WorldRecipe recipe = recipe_for(data.config.world);
    if (recipe.has_ocean && recipe.sim_margin <= 0.0f) {
        return std::nullopt;
    }
    // Profundidad del zócalo bajo el punto más bajo, en fracción del lado.
    constexpr float kPlinthDepthFrac = 0.04f;
    constexpr int kStep = 2; // celdas por tramo de pared
    // Sin vida no hay suelo ni óxidos pardos: brecha gris.
    const bool barren = !recipe_for(data.config.world).has_life;
    const glm::vec3 kRockTop =
        barren ? glm::vec3{0.40f, 0.39f, 0.38f} : glm::vec3{0.42f, 0.36f, 0.30f};
    const glm::vec3 kRockDeep =
        barren ? glm::vec3{0.18f, 0.18f, 0.18f} : glm::vec3{0.20f, 0.17f, 0.15f};
    const Heightfield& hf = data.height;
    const int res = hf.resolution();
    const float lowest = *std::min_element(hf.data().begin(), hf.data().end());
    const float floor_y = lowest - kPlinthDepthFrac * hf.size();
    const float span = std::max(data.max_height_m - floor_y, 1.0f);

    std::vector<render::Vertex> vertices;
    std::vector<std::uint32_t> indices;
    // Pared a lo largo de un lado: nodos (x, z) en orden tal que la normal
    // `out` mira hacia fuera del dominio.
    const auto wall = [&](const auto& node_at, const glm::vec3& out) {
        const auto base = static_cast<std::uint32_t>(vertices.size());
        std::uint32_t nodes = 0;
        // El último nodo cae siempre en la esquina (res − 1), aunque el paso
        // no divida al lado.
        for (int k = 0; k < res - 1 + kStep; k += kStep) {
            const glm::ivec2 c = node_at(std::min(k, res - 1));
            const float top = hf.at(c.x, c.y);
            const glm::vec3 top_color =
                glm::mix(kRockDeep, kRockTop, glm::clamp((top - floor_y) / span, 0.0f, 1.0f));
            vertices.push_back({{hf.world_x(c.x), top, hf.world_z(c.y)}, top_color, out});
            vertices.push_back({{hf.world_x(c.x), floor_y, hf.world_z(c.y)}, kRockDeep, out});
            ++nodes;
        }
        for (std::uint32_t s = 0; s + 1 < nodes; ++s) {
            const std::uint32_t a = base + 2 * s;
            indices.insert(indices.end(), {a, a + 1, a + 2, a + 2, a + 1, a + 3});
        }
    };
    wall([&](int k) { return glm::ivec2{k, 0}; }, {0.0f, 0.0f, -1.0f});
    wall([&](int k) { return glm::ivec2{res - 1 - k, res - 1}; }, {0.0f, 0.0f, 1.0f});
    wall([&](int k) { return glm::ivec2{0, res - 1 - k}; }, {-1.0f, 0.0f, 0.0f});
    wall([&](int k) { return glm::ivec2{res - 1, k}; }, {1.0f, 0.0f, 0.0f});
    return render::Mesh{vertices, indices};
}

} // namespace terrain
