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
// vacías no cortan el tramo. emit(lod, first, count, tile_begin, tile_end)
// por tramo: instancias [first, first + count) de las teselas Morton
// [tile_begin, tile_end). Con `block` > 0 los tramos tampoco cruzan bloques
// Morton alineados de `block` teselas (4 = 2x2): cajas más pequeñas para el
// recorte por oclusión, a cambio de más comandos.
template <typename Emit>
void for_each_tile_run(const int* tile_lod, const unsigned* start, Emit&& emit, int block = 0) {
    int run_lod = kTileCulled;
    unsigned run_first = 0;
    unsigned run_end = 0;
    int run_tile = 0;
    int last_tile = 0;
    for (int t = 0; t < kTilesPerCell; ++t) {
        const unsigned b = start[t];
        const unsigned e = start[t + 1];
        if (b == e) {
            continue; // tesela sin instancias de este lote
        }
        const int lod = tile_lod[t];
        // Otro bloque que la última tesela del tramo (no basta t % block == 0:
        // la primera tesela de un bloque puede no tener instancias).
        const bool new_block = block > 0 && t / block != last_tile / block;
        if (lod == run_lod && b == run_end && !new_block) {
            run_end = e;
            last_tile = t;
            continue;
        }
        if (run_lod != kTileCulled) {
            emit(run_lod, run_first, run_end - run_first, run_tile, last_tile + 1);
        }
        run_lod = lod;
        run_first = b;
        run_end = e;
        run_tile = t;
        last_tile = t;
    }
    if (run_lod != kTileCulled) {
        emit(run_lod, run_first, run_end - run_first, run_tile, last_tile + 1);
    }
}

} // namespace veg
