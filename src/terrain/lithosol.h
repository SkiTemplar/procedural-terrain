#pragma once

// Cubierta vegetal de los litosoles volcánicos: la planta que arraiga donde
// el suelo es demasiado delgado para que la ecología lo clasifique como
// pradera (Material::Rock). La lava fracturada y la escoria retienen agua y
// ceniza en grietas y poros, así que la colonización depende de la edad de la
// superficie y no solo del espesor de suelo; la roca cristalina de los demás
// mundos no tiene esa porosidad y sigue desnuda.

#include "terrain/biome.h"
#include "terrain/generator.h"

namespace terrain {

// Sitio de una celda de roca volcánica.
struct LithosolSite {
    float age_yr = 0.0f;    // edad de la colada o del piroclasto
    float tan_slope = 0.0f; // tanβ a escala de ~12 m
    float concavity = 0.0f; // > 0 vaguada, < 0 espolón (a ~30 m)
    float altitude = 0.0f;  // 0 = límite del bosque, 1 = línea de nieve
    float patch = 0.5f;     // [0, 1] ruido que desplaza el umbral de retención
    Biome biome = Biome::TemperateForest;
};

// Densidades relativas a las de una pradera sobre suelo formado.
struct LithosolCover {
    float herb = 0.0f;  // [0, 1] gramíneas y herbáceas
    float shrub = 0.0f; // [0, 1] matorral leñoso
    float tree = 0.0f;  // [0, 1] pies dispersos y achaparrados
};

[[nodiscard]] LithosolCover lithosol_cover(const LithosolSite& site) noexcept;

// Lee los campos del mundo en cada celda de la malla fina. Fuera del mundo
// volcán, o en una celda que no sea roca, la cubierta es nula.
class LithosolMapper {
public:
    explicit LithosolMapper(const TerrainData& data);
    [[nodiscard]] LithosolCover at(int x, int z) const;

private:
    const TerrainData* data_;
    float tree_line_ = 1.0f;
    float alpine_span_ = 1.0f; // límite del bosque → línea de nieve (m)
    bool active_ = false;
};

} // namespace terrain
