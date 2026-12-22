#pragma once

#include "terrain/biome.h"
#include "terrain/detail.h"
#include "terrain/generator.h"

#include <glm/glm.hpp>

#include <vector>

// Vegetación ligada al borde del agua, que no sale de la tirada por celda de
// los materiales de tierra: hojas flotantes en agua quieta, carrizal de
// orilla, barrón de duna y madera de deriva. Sin OpenGL: la siembra es una
// función pura del mundo generado y de su seed.
namespace veg {

struct PlantSite {
    terrain::Species species = terrain::Species::AtlanticReed;
    glm::vec3 position{0.0f};
    float scale = 1.0f;
    float yaw = 0.0f;
    float value = 1.0f; // variación individual de luminosidad (tinte)
};

// Influencia del viento salino [0, 1] en una rejilla gruesa del dominio: cae
// con la distancia al mar y con el abrigo del relieve frente al viento. Cero
// en los mundos sin océano.
class CoastNiche {
public:
    explicit CoastNiche(const terrain::TerrainData& data);
    [[nodiscard]] float at(float wx, float wz) const;

private:
    int res_ = 0;
    float size_m_ = 1.0f;
    std::vector<float> salt_;
};

// ¿Hay lámina de agua dulce a `cells` celdas o menos de (x, z)?
[[nodiscard]] bool water_within(const terrain::TerrainData& data, int x, int z, int cells);

// Balsas de hojas flotantes: lagos de agua somera y quieta, en corros y con
// preferencia por la orilla abrigada (el pecíolo sale del fondo).
[[nodiscard]] std::vector<PlantSite> floating_plants(const terrain::TerrainData& data);

// Helófitos: franja a ras de agua en orillas de poca pendiente y sin rápidos.
[[nodiscard]] std::vector<PlantSite> reed_beds(const terrain::TerrainData& data,
                                               const terrain::DetailSampler& sampler);

// Playa: barrón sobre la berma, fuera del alcance del oleaje, y madera de
// deriva en la línea de pleamar, más cuanta más energía de ola la trae.
[[nodiscard]] std::vector<PlantSite> strand_plants(const terrain::TerrainData& data,
                                                   const terrain::DetailSampler& sampler);

} // namespace veg
