#pragma once

#include "terrain/generator.h"
#include "terrain/impacts.h"

// Mundo «luna»: recorte de superficie lunar esculpido por la historia de
// impactos (WorldRecipe::relief == ReliefEngine::Impacts).
namespace terrain {

// Inundación de un mar basáltico durante la historia (si el seed la da).
struct MareEvent {
    bool happens = false;
    float age_ga = 0.0f;         // emplazamiento de la lava
    float level_quantile = 0.0f; // cota de la lava: cuantil del relieve de entonces
};

// Historia de impactos del recorte (determinista por seed). El diámetro
// mínimo es el que resuelve la malla fina: dos celdas.
[[nodiscard]] impacts::HistoryParams moon_history_params(const TerrainConfig& cfg);
[[nodiscard]] MareEvent moon_mare_event(const TerrainConfig& cfg);

// Relieve lunar en data.height: bombardeo cronológico sobre una corteza
// plana, degradación difusiva por épocas, mar de lava si lo hay, y el albedo
// del regolito (data.surface_albedo) por composición y madurez.
void build_moon_relief(TerrainData& data, const TerrainConfig& cfg);

} // namespace terrain
