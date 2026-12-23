#pragma once

#include "terrain/floodplain.h"
#include "terrain/macro_priors.h"

#include <cstdint>
#include <vector>

// Mundo «selva»: llanura aluvial de un río de meandros. El relieve sale de la
// historia del cauce (terrain/meander.h y terrain/floodplain.h) sobre una
// terraza de tierra firme que el LEM disecciona.
namespace terrain {

// Red de drenaje D8 del relieve final en la rejilla simulada.
struct JungleDrainage {
    std::vector<std::uint32_t> receiver;
    std::vector<float> area_m2;
    std::vector<float> filled_m;  // cota con las depresiones llenas
};

struct JungleBuild {
    int sres = 0;
    int margin = 0;
    float width_m = 0.0f;                  // anchura de cauce lleno del río
    floodplain::Result history;            // cotas, edades y meandros abandonados
    std::vector<float> surface_age_yr;
    std::vector<float> alluvium_m;
    std::vector<float> denudation;
    JungleDrainage drainage;
};

[[nodiscard]] JungleBuild build_jungle(const PriorsContext& ctx);

// Priority-flood desde la celda por la que sale el cauce (el resto del borde
// es cerrado) con el aporte exterior `inflow_m2` en la celda por la que entra.
[[nodiscard]] JungleDrainage river_drainage(const std::vector<float>& z, int sres,
                                            const floodplain::Grid& grid,
                                            const std::vector<glm::vec2>& axis, float inflow_m2);

} // namespace terrain
