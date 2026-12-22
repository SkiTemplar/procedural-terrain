#include "fauna/flocks.h"

#include "fauna/random.h"
#include "terrain/world_recipe.h"

#include <glm/geometric.hpp>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace fauna {

namespace {

constexpr double kTau = 6.283185307179586;
constexpr float kGravity = 9.81f;
// Semipaso de las diferencias centrales que dan rumbo y alabeo.
constexpr double kPoseStepS = 0.22;
constexpr float kMaxBankRad = 1.0f;
constexpr float kMaxPitchSin = 0.55f;

// Claves de azar por individuo: una por magnitud.
enum Key : std::uint32_t {
    kAlong = 1, kSide, kUp, kPhaseA, kPhaseB, kPhaseC, kRateA, kRateB,
    kWing, kWingRate, kGlide, kSize, kThermalSpin, kTilePresence, kTileX, kTileZ,
};

// Seno lento con frecuencia y fase propias: base de todos los vaivenes.
float sway(std::uint32_t id, std::uint32_t phase_key, double hz, double t) {
    const double turns = hz * t + static_cast<double>(unit(id, phase_key));
    return static_cast<float>(std::sin(kTau * (turns - std::floor(turns))));
}

// Puesto en la formación respecto al guía: metros por detrás, a la derecha y
// por encima (nunca por debajo) de la ruta.
struct Slot {
    double behind = 0.0;
    float side = 0.0f;
    float up = 0.0f;
};

// Los guacamayos vuelan emparejados: los dos de una pareja comparten vaivén.
Slot macaw_slot(const Flock& f, int i, double t) {
    const auto pair = static_cast<std::uint32_t>(i / 2);
    const std::uint32_t id = mix(f.seed, 100u + pair);
    const float mate = i % 2 == 0 ? 0.0f : 1.0f;
    const float lane = (pair % 2 == 0 ? 1.0f : -1.0f) * static_cast<float>((pair + 1) / 2);
    return {static_cast<double>(static_cast<float>(pair) * 5.0f + range(id, kAlong, 0.0f, 3.0f)
                                + 0.7f * mate),
            lane * 3.2f + 1.5f * mate + 0.8f * sway(id, kPhaseA, 0.07, t),
            1.2f + range(id, kUp, 0.0f, 3.0f) + 0.3f * mate + 0.9f * sway(id, kPhaseB, 0.11, t)};
}

Slot heron_slot(const Flock& f, int i, double t) {
    const std::uint32_t id = mix(f.seed, static_cast<std::uint32_t>(i));
    return {static_cast<double>(static_cast<float>(i) * 7.0f + range(id, kAlong, 0.0f, 4.0f)),
            range(id, kSide, -2.0f, 2.0f) + 0.8f * sway(id, kPhaseA, 0.05, t),
            0.6f + range(id, kUp, 0.0f, 1.5f) + 0.5f * sway(id, kPhaseB, 0.08, t)};
}

// Las gaviotas merodean repartidas por media ruta, cada una a su aire.
Slot gull_slot(const Flock& f, int i, double t) {
    const std::uint32_t id = mix(f.seed, static_cast<std::uint32_t>(i));
    return {static_cast<double>(unit(id, kAlong)) * 0.55 * f.path.length()
                + 6.0 * static_cast<double>(sway(id, kPhaseC, 0.03, t)),
            range(id, kSide, -9.0f, 9.0f) + 6.0f * sway(id, kPhaseA, range(id, kRateA, 0.04f, 0.07f), t),
            4.0f + range(id, kUp, 0.0f, 9.0f)
                + 3.5f * sway(id, kPhaseB, range(id, kRateB, 0.05f, 0.09f), t)};
}

// Planeo dinámico de la pardela: sube y vira contra el viento, cae a ras de
// ola a favor; vaivén lateral y vertical de la misma frecuencia.
Slot shearwater_slot(const Flock& f, int i, double t) {
    const std::uint32_t id = mix(f.seed, static_cast<std::uint32_t>(i));
    const double hz = static_cast<double>(range(id, kRateA, 0.075f, 0.105f));
    const float rise = 0.5f + 0.5f * sway(id, kPhaseB, hz, t);
    return {static_cast<double>(range(id, kAlong, 0.0f, 90.0f)),
            range(id, kSide, -10.0f, 10.0f) + 8.0f * sway(id, kPhaseB, hz, t + 0.25 / hz),
            range(id, kUp, 0.0f, 0.8f) + 6.5f * rise * rise};
}

Slot slot(const Flock& f, int i, double t) {
    switch (f.species) {
        case Species::Macaw: return macaw_slot(f, i, t);
        case Species::Heron: return heron_slot(f, i, t);
        case Species::Gull: return gull_slot(f, i, t);
        case Species::Shearwater: return shearwater_slot(f, i, t);
        case Species::Vulture:
        case Species::Morpho: break;
    }
    return {};
}

// Térmica: todos giran en el mismo sentido, cada uno con su radio y su cota;
// la columna deriva despacio.
glm::vec3 thermal_position(const Flock& f, int i, double t) {
    const std::uint32_t id = mix(f.seed, static_cast<std::uint32_t>(i));
    const float r = f.spread_m * range(id, kSide, 0.55f, 1.0f);
    const double spin = unit(f.seed, kThermalSpin) < 0.5f ? 1.0 : -1.0;
    const double omega = static_cast<double>(traits(f.species).speed_mps / r);
    const double a = std::fmod(spin * omega * t, kTau)
                   + kTau * static_cast<double>(unit(id, kPhaseA));
    const float drift = 0.4f * f.spread_m;
    return {f.center.x + r * static_cast<float>(std::cos(a)) + drift * sway(f.seed, kPhaseA, 0.0031, t),
            f.base_y + range(id, kUp, 0.0f, 110.0f) + 9.0f * (1.0f + sway(id, kPhaseB, 0.008, t)),
            f.center.z + r * static_cast<float>(std::sin(a)) + drift * sway(f.seed, kPhaseB, 0.0023, t)};
}

// Revoloteo de mariposa: vuelta amplia con quiebros cortos superpuestos y
// saltitos verticales al ritmo de cada aletazo fuerte.
glm::vec3 butterfly_position(const Flock& f, double t) {
    const double hz = static_cast<double>(traits(f.species).speed_mps / f.spread_m) / kTau;
    const float r = f.spread_m;
    const float wide_x = sway(f.seed, kPhaseA, hz, t + 0.25 / hz);
    const float wide_z = sway(f.seed, kPhaseA, hz, t);
    return {f.center.x + r * (0.80f * wide_x + 0.11f * sway(f.seed, kPhaseB, 2.7 * hz, t)
                              + 0.02f * sway(f.seed, kRateA, 0.6, t)),
            f.base_y + 1.0f + 0.9f * (1.0f + sway(f.seed, kPhaseC, 1.6 * hz, t))
                + 0.22f * (1.0f + sway(f.seed, kUp, 0.83, t)),
            f.center.z + r * (0.80f * wide_z + 0.11f * sway(f.seed, kSide, 3.1 * hz, t)
                              + 0.02f * sway(f.seed, kRateB, 0.7, t))};
}

glm::vec3 position(const Flock& f, int i, double t) {
    if (f.species == Species::Vulture) {
        return thermal_position(f, i, t);
    }
    if (f.species == Species::Morpho) {
        return butterfly_position(f, t);
    }
    const Slot s = slot(f, i, t);
    const double lead = static_cast<double>(traits(f.species).speed_mps) * t
                      + static_cast<double>(unit(f.seed, kAlong)) * f.path.length();
    const FlightPath::Sample p = f.path.at(lead - s.behind);
    return p.position + p.right * s.side + glm::vec3{0.0f, s.up, 0.0f};
}

// Rumbo unitario con el cabeceo acotado (una mariposa que sube casi en
// vertical no se pone de pie).
glm::vec3 heading(const glm::vec3& delta) {
    const float len = glm::length(delta);
    if (len < 1e-5f) {
        return {1.0f, 0.0f, 0.0f};
    }
    glm::vec3 d = delta / len;
    d.y = std::clamp(d.y, -kMaxPitchSin, kMaxPitchSin);
    const float flat = std::sqrt(d.x * d.x + d.z * d.z);
    if (flat < 1e-5f) {
        return {1.0f, 0.0f, 0.0f};
    }
    const float k = std::sqrt(1.0f - d.y * d.y) / flat;
    return {d.x * k, d.y, d.z * k};
}

// Batir o planear: umbral suave sobre dos senos lentos, calibrado para que la
// fracción de tiempo batiendo sea `beat_share`.
float wing_power(const Flock& f, std::uint32_t id, double t) {
    const float share = traits(f.species).beat_share;
    const float wave = 0.65f * sway(id, kGlide, 0.13, t) + 0.35f * sway(id, kPhaseC, 0.31, t);
    const float threshold = std::cos(glm::pi<float>() * share) * 0.75f;
    const float x = std::clamp((wave - threshold) / 0.24f + 0.5f, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

} // namespace

Pose pose(const Flock& flock, int individual, double t) {
    const glm::vec3 before = position(flock, individual, t - kPoseStepS);
    const glm::vec3 after = position(flock, individual, t + kPoseStepS);
    Pose out;
    out.position = position(flock, individual, t);
    out.forward = heading(after - before);
    // Viraje coordinado: el alabeo compensa la aceleración lateral.
    const glm::vec3 right = glm::normalize(glm::vec3{-out.forward.z, 0.0f, out.forward.x});
    const float step = static_cast<float>(kPoseStepS);
    const float lateral =
        glm::dot(after - 2.0f * out.position + before, right) / (step * step);
    out.bank = std::clamp(std::atan(lateral / kGravity), -kMaxBankRad, kMaxBankRad);

    const std::uint32_t id = mix(flock.seed, static_cast<std::uint32_t>(individual));
    const double hz = static_cast<double>(traits(flock.species).beat_hz
                                          * range(id, kWingRate, 0.92f, 1.08f));
    const double turns = hz * t + static_cast<double>(unit(id, kWing));
    out.wing_phase = static_cast<float>(kTau * (turns - std::floor(turns)));
    out.wing_power = wing_power(flock, id, t);
    out.scale = range(id, kSize, 0.93f, 1.07f);
    return out;
}

namespace {

// Fracción de celdas de claro u orilla con mariposa.
constexpr float kButterflyShare = 0.10f;
constexpr float kClearingForest = 0.45f;
constexpr float kButterflyRangeM = 5.5f;

bool near_fresh_water(const HabitatGrid& h, int x, int z) {
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int nx = std::clamp(x + dx, 0, h.resolution() - 1);
            const int nz = std::clamp(z + dz, 0, h.resolution() - 1);
            if (h.at(nx, nz).fresh > 0.02f) {
                return true;
            }
        }
    }
    return false;
}

bool butterfly_habitat(const HabitatGrid& h, int x, int z) {
    const HabitatCell& c = h.at(x, z);
    // Sobre la lámina abierta no: la orilla es tierra con agua al lado.
    return c.biome == terrain::Biome::Rainforest && c.fresh < 0.4f
        && (c.forest < kClearingForest || near_fresh_water(h, x, z));
}

} // namespace

Butterflies::Butterflies(const terrain::TerrainData& data, const HabitatGrid& habitat)
    : seed_(mix(data.config.seed, 0x4D4F5250u)),
      res_(habitat.resolution()),
      cell_m_(habitat.cell_size()),
      half_m_(habitat.half_size()) {
    if (!terrain::recipe_for(data.config.world).has_life) {
        res_ = 0;
        return;
    }
    floor_m_.assign(static_cast<std::size_t>(res_) * static_cast<std::size_t>(res_),
                    std::numeric_limits<float>::quiet_NaN());
    for (int z = 0; z < res_; ++z) {
        for (int x = 0; x < res_; ++x) {
            const std::size_t i = habitat.index(x, z);
            const std::uint32_t id = mix(seed_, static_cast<std::uint32_t>(i));
            if (unit(id, kTilePresence) < kButterflyShare && butterfly_habitat(habitat, x, z)) {
                floor_m_[i] = habitat.at(x, z).floor_m;
                ++total_;
            }
        }
    }
}

void Butterflies::gather(const glm::vec3& p, float radius_m, std::vector<Flock>& out) const {
    const auto cell = [&](float w) {
        return static_cast<int>(std::floor((w + half_m_) / cell_m_));
    };
    // El revoloteo cabe en la celda: basta con centrarlo sin salirse.
    const float range_m = std::min(kButterflyRangeM, 0.45f * cell_m_);
    const float slack = std::max(0.5f * cell_m_ - range_m, 0.0f);
    for (int z = std::max(cell(p.z - radius_m), 0); z <= std::min(cell(p.z + radius_m), res_ - 1); ++z) {
        for (int x = std::max(cell(p.x - radius_m), 0); x <= std::min(cell(p.x + radius_m), res_ - 1); ++x) {
            const auto i = static_cast<std::uint32_t>(z * res_ + x);
            if (std::isnan(floor_m_[i])) {
                continue;
            }
            Flock f;
            f.species = Species::Morpho;
            f.seed = mix(seed_, i);
            f.count = 1;
            f.base_y = floor_m_[i];
            f.spread_m = range_m;
            f.center = {(static_cast<float>(x) + 0.5f) * cell_m_ - half_m_
                            + range(f.seed, kTileX, -slack, slack),
                        f.base_y + 2.0f,
                        (static_cast<float>(z) + 0.5f) * cell_m_ - half_m_
                            + range(f.seed, kTileZ, -slack, slack)};
            f.radius = range_m + 2.0f;
            out.push_back(std::move(f));
        }
    }
}

} // namespace fauna
