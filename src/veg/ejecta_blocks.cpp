#include "veg/ejecta_blocks.h"

#include "terrain/value_noise.h"
#include "terrain/world_recipe.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace veg {

namespace {

constexpr float kTwoPi = 6.2831853f;
// Bloques por m²: llanura entre cráteres y brecha de impacto (material grava).
constexpr float kPlainPerM2 = 0.0045f;
constexpr float kBrecciaPerM2 = 0.030f;
// Pendiente (tan) a partir de la cual un bloque rueda hasta el pie.
constexpr float kRestTan = 0.55f;
// Los bloques se agrupan en campos de esta longitud (m).
constexpr float kFieldM = 90.0f;
// Escala del modelo (que mide de 1 a 4 m): la frecuencia cae con el cubo del
// tamaño, como en los campos de bloques de Viking y Pathfinder.
constexpr float kMinScale = 0.13f;
constexpr float kMaxScale = 0.95f;
// Parte del bloque enterrada en el polvo, en fracción de su escala.
constexpr float kBuried = 0.16f;

float hash01(int x, int z, std::uint32_t salt) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u
                    + static_cast<std::uint32_t>(z) * 668265263u + salt * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

// Inversa de N(>s) ∝ s⁻², truncada en [kMinScale, kMaxScale].
float block_scale(float u) {
    const float lo = 1.0f / (kMinScale * kMinScale);
    const float hi = 1.0f / (kMaxScale * kMaxScale);
    return 1.0f / std::sqrt(lo + u * (hi - lo));
}

} // namespace

std::vector<BlockSite> ejecta_blocks(const terrain::TerrainData& data,
                                     const terrain::DetailSampler& sampler) {
    const terrain::WorldRecipe recipe = terrain::recipe_for(data.config.world);
    const terrain::Heightfield& hf = data.height;
    const int res = hf.resolution();
    std::vector<BlockSite> out;
    if (recipe.has_life || !recipe.has_atmosphere || data.material.size() != hf.data().size()) {
        return out;
    }
    const float cell = hf.cell_size();
    const std::uint32_t salt = data.config.seed;
    for (int z = 1; z < res - 1; ++z) {
        for (int x = 1; x < res - 1; ++x) {
            const terrain::Material m =
                data.material[static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                              + static_cast<std::size_t>(x)];
            const float density = m == terrain::Material::Gravel ? kBrecciaPerM2 : kPlainPerM2;
            const float roll = hash01(x, z, salt + 401u);
            if (m == terrain::Material::Rock || roll >= 2.0f * density * cell * cell) {
                continue;
            }
            const float wx = hf.world_x(x) + (hash01(x, z, salt + 402u) - 0.5f) * cell;
            const float wz = hf.world_z(z) + (hash01(x, z, salt + 403u) - 0.5f) * cell;
            // Media 1 y mínimo casi 0: hay calvas entre campo y campo.
            const float field = 2.0f * terrain::value_noise(wx / kFieldM + 3.1f, wz / kFieldM - 8.7f);
            if (roll >= field * density * cell * cell) {
                continue;
            }
            const glm::vec3 n = hf.normal_at(x, z);
            if (std::hypot(n.x, n.z) > kRestTan * n.y) {
                continue;
            }
            const float scale = block_scale(hash01(x, z, salt + 404u));
            out.push_back({{wx, sampler.height(wx, wz) - kBuried * scale, wz},
                           scale,
                           kTwoPi * hash01(x, z, salt + 405u),
                           0.75f + 0.50f * hash01(x, z, salt + 406u)});
        }
    }
    return out;
}

} // namespace veg
