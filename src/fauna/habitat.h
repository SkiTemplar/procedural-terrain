#pragma once

#include "terrain/generator.h"

#include <cstddef>
#include <vector>

namespace fauna {

// Altura del dosel sobre el suelo donde hay bosque: los árboles más altos del
// kit (ceibas emergentes) quedan alrededor de esta cota.
inline constexpr float kCanopyHeightM = 35.0f;

// Resumen de los campos simulados en celdas de ~10 m: lo que una bandada
// necesita saber del mundo. El relieve se reduce con el MÁXIMO, así que una
// trayectoria por encima de `top_m` nunca corta el terreno ni las copas.
struct HabitatCell {
    float floor_m = 0.0f;  // máximo de max(terreno, agua dulce, mar)
    float top_m = 0.0f;    // floor_m más el dosel donde hay bosque
    float forest = 0.0f;   // densidad media de bosque [0,1]
    float fresh = 0.0f;    // fracción de la celda con agua dulce [0,1]
    float sea_depth_m = 0.0f; // calado medio del mar (0 en tierra)
    float wave = 0.0f;     // energía máxima del oleaje litoral [0,1]
    float sun = 1.0f;      // insolación horneada [0,1]
    terrain::Biome biome = terrain::Biome::Tundra; // en el centro de la celda
};

class HabitatGrid {
public:
    explicit HabitatGrid(const terrain::TerrainData& data);

    int resolution() const { return res_; }
    float cell_size() const { return cell_m_; }
    float half_size() const { return half_m_; }

    const HabitatCell& at(int x, int z) const { return cells_[index(x, z)]; }
    // Celda que contiene un punto del mundo (saturada al borde).
    const HabitatCell& at_world(float wx, float wz) const;
    int to_cell(float w) const;
    float center(int i) const { return (static_cast<float>(i) + 0.5f) * cell_m_ - half_m_; }

    // Máximo de top_m en todas las celdas que toca el disco.
    float max_top(float wx, float wz, float radius_m) const;
    // Distancia (m) de cada celda a la más cercana sin lámina de agua dulce;
    // 0 fuera del agua. Marca el eje de ríos y lagos.
    const std::vector<float>& fresh_clearance() const { return clearance_; }
    float clearance_at(float wx, float wz) const;
    std::size_t index(int x, int z) const {
        return static_cast<std::size_t>(z) * static_cast<std::size_t>(res_)
             + static_cast<std::size_t>(x);
    }

private:
    int res_ = 0;
    float cell_m_ = 1.0f;
    float half_m_ = 0.0f;
    std::vector<HabitatCell> cells_;
    std::vector<float> clearance_;

    void compute_clearance();
};

} // namespace fauna
