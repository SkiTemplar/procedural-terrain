#pragma once

#include "fauna/flight_path.h"
#include "fauna/habitat.h"
#include "fauna/species.h"
#include "terrain/generator.h"

#include <glm/vec3.hpp>

#include <cstdint>
#include <vector>

namespace fauna {

// Tope de individuos con bandada propia en todo el mundo.
inline constexpr int kMaxIndividuals = 1500;

// Bandada: datos fijos desde la generación del mundo. La posición de cada
// individuo es función pura de (bandada, individuo, tiempo): no hay estado
// que integrar, así que un fotograma no depende de los anteriores.
struct Flock {
    Species species = Species::Macaw;
    std::uint32_t seed = 0;
    int count = 0;
    // Esfera que contiene a todos los individuos en cualquier instante.
    glm::vec3 center{0.0f};
    float radius = 0.0f;
    // Ruta común (vacía en urubúes y mariposas, que giran en torno a `center`).
    FlightPath path;
    float base_y = 0.0f;   // cota mínima de vuelo (térmica o mariposa)
    float spread_m = 0.0f; // radio de la térmica o del revoloteo
};

struct Pose {
    glm::vec3 position{0.0f};
    glm::vec3 forward{1.0f, 0.0f, 0.0f}; // unitario
    float bank = 0.0f;        // rad; > 0 = vira a la derecha
    float wing_phase = 0.0f;  // [0, 2π) del aleteo
    float wing_power = 0.0f;  // 0 planea, 1 bate a plena amplitud
    float scale = 1.0f;       // variación de talla del individuo
};

[[nodiscard]] Pose pose(const Flock& flock, int individual, double time_s);

// Bandadas del mundo según su hábitat (determinista por la semilla del
// mundo). Vacío en los mundos sin vida.
[[nodiscard]] std::vector<Flock> place_flocks(const terrain::TerrainData& data,
                                              const HabitatGrid& habitat);

// Mariposas morpho: cada celda de claro u orilla de la selva tiene o no la
// suya según la semilla. No se guardan una a una (solo se ven a unas decenas
// de metros): se enumeran las de alrededor de la cámara, siempre las mismas.
class Butterflies {
public:
    Butterflies(const terrain::TerrainData& data, const HabitatGrid& habitat);

    // Añade a `out` las que tienen su celda a menos de `radius_m` de `p`.
    void gather(const glm::vec3& p, float radius_m, std::vector<Flock>& out) const;
    std::size_t habitat_cells() const { return total_; }

private:
    std::uint32_t seed_ = 0;
    int res_ = 0;
    float cell_m_ = 1.0f;
    float half_m_ = 0.0f;
    std::size_t total_ = 0;
    std::vector<float> floor_m_; // cota de la celda; NaN = sin mariposa
};

} // namespace fauna
