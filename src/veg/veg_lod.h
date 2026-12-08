#pragma once

#include <glm/glm.hpp>

namespace veg {

// Distancias (m) desde la cámara al punto más cercano de la caja de una celda
// a partir de las cuales sus lotes pasan al LOD1 y al LOD2. Sin OpenGL: lo
// usan el renderer y los tests.
struct LodBands {
    float lod1_m = 0.0f;
    float lod2_m = 0.0f;
};

// Distancia euclídea de `p` al AABB [lo, hi]; 0 si está dentro.
inline float distance_to_aabb(const glm::vec3& p, const glm::vec3& lo, const glm::vec3& hi) {
    const glm::vec3 nearest = glm::clamp(p, lo, hi);
    return glm::length(p - nearest);
}

// Nivel de detalle de una celda a `distance_m` de la cámara: 0, 1 o 2. Quien
// dibuja cae al nivel más simple que tenga la malla si pide uno que no existe.
inline int select_lod(float distance_m, const LodBands& bands) {
    if (distance_m < bands.lod1_m) {
        return 0;
    }
    return distance_m < bands.lod2_m ? 1 : 2;
}

// Amplía la caja [lo, hi] con la región donde puede caer su sombra: la caja
// barrida en sentido contrario al sol (`sun_dir`, unitario y hacia el sol)
// hasta `drop_m` por debajo de su base (ladera abajo). Con el sol muy bajo se
// limita la pendiente para que la caja no crezca sin fin.
inline void sweep_shadow(glm::vec3& lo, glm::vec3& hi, const glm::vec3& sun_dir, float drop_m) {
    constexpr float kMinSunY = 0.05f;
    const float len = (hi.y - lo.y + drop_m) / glm::max(sun_dir.y, kMinSunY);
    const glm::vec3 off = -sun_dir * len;
    lo = glm::min(lo, lo + off);
    hi = glm::max(hi, hi + off);
}

// Teselas de recorte dentro de una celda: kTileSide x kTileSide. Las
// instancias de cada lote van ordenadas por tesela en orden Morton, así que
// un bloque 2x2, 4x4... de teselas es un tramo contiguo del buffer y las
// teselas visibles con el mismo LOD se dibujan en pocas llamadas.
inline constexpr int kTileSide = 8;
inline constexpr int kTilesPerCell = kTileSide * kTileSide;
inline constexpr int kTileCulled = -1;

// Índice Morton (Z-order) de la tesela (tx, tz), ambos en [0, kTileSide).
inline int tile_morton(int tx, int tz) {
    int m = 0;
    for (int b = 0; b < 3; ++b) {
        m |= ((tx >> b) & 1) << (2 * b);
        m |= ((tz >> b) & 1) << (2 * b + 1);
    }
    return m;
}

// Recorre los tramos a dibujar de un lote: `tile_lod[t]` es el LOD de la
// tesela Morton t o kTileCulled, y `start` (kTilesPerCell + 1 entradas) los
// offsets de sus instancias. Une teselas consecutivas del mismo LOD; las
// vacías no cortan el tramo. emit(lod, first, count) por tramo.
template <typename Emit>
void for_each_tile_run(const int* tile_lod, const unsigned* start, Emit&& emit) {
    int run_lod = kTileCulled;
    unsigned run_first = 0;
    unsigned run_end = 0;
    for (int t = 0; t < kTilesPerCell; ++t) {
        const unsigned b = start[t];
        const unsigned e = start[t + 1];
        if (b == e) {
            continue; // tesela sin instancias de este lote
        }
        const int lod = tile_lod[t];
        if (lod == run_lod && b == run_end) {
            run_end = e;
            continue;
        }
        if (run_lod != kTileCulled) {
            emit(run_lod, run_first, run_end - run_first);
        }
        run_lod = lod;
        run_first = b;
        run_end = e;
    }
    if (run_lod != kTileCulled) {
        emit(run_lod, run_first, run_end - run_first);
    }
}

} // namespace veg
