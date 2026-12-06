#pragma once

// Campo de bioma sobre un TerrainData: lo asigna la clasificación de
// materiales (generator.cpp) con la ecología de cada celda y lo leen la
// paleta, la vegetación y el volcado.

#include "terrain/biome.h"
#include "terrain/ecology.h"
#include "terrain/generator.h"

#include <array>
#include <cstddef>
#include <vector>

namespace terrain {

// Nicho de ribera [0, 1] por celda de la malla fina: 1 junto a un río o
// lago y cayendo con la distancia (~45 m) y con la altura sobre su lámina
// (~5 m): hasta donde la raíz alcanza el freático del cauce. El mar no
// cuenta (agua salada).
[[nodiscard]] std::vector<float> riparian_niche(const TerrainData& data);

// Nicho de la celda (x, z) para el reparto de especies: ribera (de
// riparian_niche), umbría por la normal de ladera, frío por la cota,
// pedregosidad por la pendiente y continentalidad del mundo.
[[nodiscard]] Niche site_niche(const TerrainData& data, const EcoClimate& climate, int x,
                               int z, float riparian);

// Clasificador por celda. Precalcula la lluvia regional (advección
// orográfica suavizada a ~1.5 km: el bioma es clima de región, no de ladera)
// y una tabla de PET por temperatura.
class BiomeMapper {
public:
    BiomeMapper(const TerrainData& data, const EcoClimate& climate);

    struct Cell {
        Biome biome = Biome::TemperateForest;
        float forest = 0.0f; // densidad de bosque con el tope del bioma
    };
    // Celda con ecología evaluada: el mes cálido es el del árbol (con
    // radiación, viento y la perturbación de microclima) y la lluvia, la
    // regional perturbada por `in.edge`.
    [[nodiscard]] Cell classify(int x, int z, const EcoCell& eco, const EcoInputs& in) const;
    // Celdas sin ecología (agua, orilla): clima zonal de su cota.
    [[nodiscard]] Biome zonal(int x, int z) const;
    [[nodiscard]] float riparian_at(std::size_t i) const { return riparian_[i]; }

private:
    [[nodiscard]] float regional_precip_mm(int x, int z) const;
    [[nodiscard]] float pet_mm(float warm_month_c) const;
    [[nodiscard]] BiomeClimate climate_at(int x, int z, float warm_month_c,
                                          float precip_k) const;

    const TerrainData* data_;
    EcoClimate climate_;
    std::vector<float> regional_; // lluvia relativa regional, grid regional_res_²
    int regional_res_ = 0;
    std::vector<float> pet_table_; // PET por mes cálido desde kPetTableMinC
    std::vector<float> riparian_;
};

// Aspecto del suelo en (wx, wz) mezclado entre los biomas de un entorno de
// ~12 m (ecotono sin raya). Bosque templado si el mundo no tiene biomas.
[[nodiscard]] GroundLook ground_look_at(const TerrainData& data, float wx, float wz);

// Bioma de la celda más cercana a (wx, wz); bosque templado si no hay campo.
[[nodiscard]] Biome biome_near(const TerrainData& data, float wx, float wz);

// Métricas del volcado: reparto de biomas, dosel y especies sobre tierra.
struct BiomeReport {
    std::array<double, kBiomeCount> land_pct{};
    std::array<double, kBiomeCount> canopy_mean{}; // forest_density media por bioma
    double canopy_mean_land = 0.0;                 // cobertura de dosel media en tierra
    // Reparto esperado de los árboles por especie (%): pesos del nicho de
    // cada celda ponderados por su densidad de bosque.
    std::array<double, kSpeciesCount> tree_share{};
    std::size_t land_cells = 0;
};

[[nodiscard]] BiomeReport biome_report(const TerrainData& data);

} // namespace terrain
