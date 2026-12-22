#pragma once

namespace terrain {

// Hash determinista → [0,1): variación sutil de tono por vértice.
float hash01(int x, int z);

// Value noise sobre la retícula de hash01: determinista y compartido entre
// niveles de LOD, la paleta y la siembra (mismo mundo → mismos parches, sin
// popping).
float value_noise(float x, float z);

} // namespace terrain
