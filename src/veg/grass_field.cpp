#include "veg/grass_field.h"

#include "terrain/mesher.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace veg {

namespace {

// El césped se genera hasta kRadius; el DESVANECIDO visual lo hace el shader
// de hierba (encoge la altura entre ~70 y ~104 m). Por eso el radio de
// generación va justo por fuera del fin del fade: las briznas del borde ya se
// dibujan a altura ~0 y reconstruir el campo al moverse no produce "pop".
constexpr float kRadius = 108.0f;      // m: alcance de generación
constexpr float kRebuildMove = 24.0f;  // m: reconstruir al desplazarse esto
// Fracción del anillo de agua con la que toda la hierba de ribera sigue verde.
constexpr float kRiparianGreenRing = 0.4f;
constexpr int kPerCell = 16;           // candidatos a card por celda (~2.4 m)

// Matas agrupadas (iter. 5 del bucle de arte): con densidad uniforme el
// césped se leía como briznas sueltas sobre caras lisas. Un ruido de ~3 m
// reparte manchas densas y altas y huecos ralos; el 20 % de los candidatos
// sobrevive siempre, el resto según la mancha.
float clump_at(float wx, float wz) {
    return terrain::value_noise(wx * 0.33f + 41.0f, wz * 0.33f - 17.0f);
}

float hash01(std::uint32_t x, std::uint32_t z, std::uint32_t salt) {
    std::uint32_t h = x * 374761393u + z * 668265263u + salt * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

} // namespace

GrassField::GrassField(const terrain::TerrainData& data,
                       const terrain::DetailSampler& sampler)
    : data_(&data), sampler_(&sampler), lithosol_(data), snow_(data, sampler),
      model_(make_grass()) {}

void GrassField::update(const glm::vec3& camera_pos) {
    const glm::vec2 c{camera_pos.x, camera_pos.z};
    if (!mesh_ || glm::length(c - last_center_) > kRebuildMove) {
        rebuild(camera_pos);
        last_center_ = c;
    }
}

void GrassField::rebuild(const glm::vec3& camera_pos) {
    const auto& hf = data_->height;
    const int res = hf.resolution();
    const float cell = hf.cell_size();
    const float half = data_->config.size_m * 0.5f;
    const float r2 = kRadius * kRadius;

    const auto clampi = [res](int v) { return std::clamp(v, 0, res - 1); };
    const int cx0 = clampi(static_cast<int>((camera_pos.x - kRadius + half) / cell));
    const int cx1 = clampi(static_cast<int>((camera_pos.x + kRadius + half) / cell));
    const int cz0 = clampi(static_cast<int>((camera_pos.z - kRadius + half) / cell));
    const int cz1 = clampi(static_cast<int>((camera_pos.z + kRadius + half) / cell));

    std::vector<render::Instance> inst;
    inst.reserve(8192);
    const std::uint32_t salt = data_->config.seed ^ 0x6A55u;

    // ¿Hay agua cerca? Anillo barato de muestras (~4 y ~8 celdas): la ribera
    // húmeda lleva césped más alto y frondoso (decisión "mezcla por zona").
    // Devuelve la fracción del anillo con lámina: el verde de la ribera de un
    // mundo seco se apaga con ella.
    const auto near_water = [&](int x, int z) -> float {
        int wet = 0;
        static const int off[8][2] = {{4, 0}, {-4, 0}, {0, 4}, {0, -4},
                                      {6, 6}, {-6, 6}, {6, -6}, {-6, -6}};
        for (const auto& o : off) {
            const int nx = std::clamp(x + o[0], 0, res - 1);
            const int nz = std::clamp(z + o[1], 0, res - 1);
            if (!std::isnan(data_->hydrology.water_level[
                    static_cast<size_t>(nz) * static_cast<size_t>(res)
                    + static_cast<size_t>(nx)])) {
                ++wet;
            }
        }
        return static_cast<float>(wet) / 8.0f;
    };

    // ¿Playa cerca? El césped se retira ~5 celdas del litoral (feedback
    // 2026-07-08 "verde en las playas"): en las celdas de hierba justo detrás
    // de la arena, el césped se leía como verde SOBRE la playa desde el suelo.
    const auto near_shore = [&](int x, int z) -> bool {
        for (int dz = -5; dz <= 5; dz += 5) {
            for (int dx = -5; dx <= 5; dx += 5) {
                const int nx = std::clamp(x + dx, 0, res - 1);
                const int nz = std::clamp(z + dz, 0, res - 1);
                if (data_->wave_energy[static_cast<size_t>(nz)
                        * static_cast<size_t>(res) + static_cast<size_t>(nx)]
                    > 0.005f) {
                    return true;
                }
            }
        }
        return false;
    };

    for (int z = cz0; z <= cz1; ++z) {
        for (int x = cx0; x <= cx1; ++x) {
            const size_t i = static_cast<size_t>(z) * static_cast<size_t>(res)
                           + static_cast<size_t>(x);
            const auto m = data_->material[i];
            // Roca volcánica: la hierba de grieta o el césped de andosol que
            // le corresponde por su edad (terrain/lithosol.h).
            const bool thin_soil = m == terrain::Material::Rock;
            const float thin_herb = thin_soil ? lithosol_.at(x, z).herb : 0.0f;
            if (m != terrain::Material::Grass && m != terrain::Material::Forest
                && thin_herb <= 0.0f) {
                continue;
            }
            if (!std::isnan(data_->hydrology.water_level[i])) {
                continue; // lámina de agua: sin césped
            }
            if (near_shore(x, z)) {
                continue; // backshore de playa: sin césped que invada la arena
            }
            const float snow_free = herb_snow_share(snow_.at(hf.world_x(x), hf.world_z(z)));
            if (snow_free <= 0.0f) {
                continue; // la nieve pintada entierra la hierba
            }
            // Altura por ZONA (feedback 2026-07-08): corto en pradera llana,
            // alto en ladera y ribera. Pendiente desde la normal del terreno.
            const glm::vec3 nrm = hf.normal_at(x, z);
            const float slope = std::sqrt(std::max(0.0f, 1.0f - nrm.y * nrm.y))
                              / std::max(nrm.y, 1e-3f);
            // Altura de zona ACOTADA (la anterior se disparaba en ladera+ribera
            // y salían cards enormes): corta en llano (~0.14 m), alta en ladera
            // (~0.42 m), ribera algo más; techo 0.5 m.
            float base_h = 0.14f + 0.28f * std::min(slope / 0.6f, 1.0f);
            const float water_ring = near_water(x, z);
            const bool riparian = water_ring > 0.0f;
            if (riparian) {
                base_h += 0.10f; // pasto húmedo de ribera, algo más alto
            }
            // Bajo bosque denso hay menos hierba y más corta (sombra).
            // El bioma manda en la cubierta: un suelo de selva casi no tiene.
            const float cover = data_->biome.size() == data_->material.size()
                                    ? terrain::biome_traits(data_->biome[i]).grass_cover
                                    : 1.0f;
            const float density =
                thin_soil ? thin_herb
                          : ((m == terrain::Material::Forest) ? 0.45f : 1.0f) * cover;
            if (m == terrain::Material::Forest) {
                base_h *= 0.7f;
            }
            base_h = std::min(base_h, 0.5f);
            // Empardecido acoplado al suelo (mismas señales que ground_color:
            // clima + altitud): sin esto el césped seguía verde fresco sobre
            // laderas/sectores fríos que el suelo ya empardece — capa verde
            // flotante (auditoría 2026-07-09). El tinte multiplica el verde de
            // la brizna hacia pardo donde el terreno se seca.
            const float climate = data_->climate[i];
            const float dryness = std::clamp(
                std::clamp((hf.at(x, z) - 200.0f) / 400.0f, 0.0f, 1.0f) * 0.30f
                    + (1.0f - climate) * 0.18f,
                0.0f, 0.6f);
            const glm::vec3 green_tint{1.0f + 0.55f * dryness, 1.0f + 0.10f * dryness,
                                       1.0f - 0.38f * dryness};
            // En un bioma árido manda la hierba del bioma (estepa y desierto,
            // pajiza); solo bebe la que tiene el agua al alcance de la raíz.
            const terrain::DryHerb dry =
                snow_.palette().dry_herb_at(hf.world_x(x), hf.world_z(z));
            const float watered = glm::smoothstep(0.0f, kRiparianGreenRing, water_ring);
            // Luz baked del terreno en el césped (feedback 2026-07-10): la
            // sombra arrojada + AO oscurecen la hierba que cae en sombra, como
            // el suelo bajo ella.
            const float grass_light =
                (0.5f + 0.5f * sampler_->shadow_at(hf.world_x(x), hf.world_z(z)))
                * (0.7f + 0.3f * sampler_->sky_ao_at(hf.world_x(x), hf.world_z(z)));
            const float wanted = kPerCell * density * snow_free;
            // La parte fraccionaria se sortea por celda.
            const int n = static_cast<int>(wanted + hash01(static_cast<std::uint32_t>(x),
                                                           static_cast<std::uint32_t>(z),
                                                           salt + 77u));
            for (int k = 0; k < n; ++k) {
                const auto ku = static_cast<std::uint32_t>(k);
                const float jx = hash01(static_cast<std::uint32_t>(x),
                                        static_cast<std::uint32_t>(z), salt + ku * 2u)
                               - 0.5f;
                const float jz = hash01(static_cast<std::uint32_t>(x),
                                        static_cast<std::uint32_t>(z), salt + ku * 2u + 1u)
                               - 0.5f;
                const float wx = hf.world_x(x) + jx * cell;
                const float wz = hf.world_z(z) + jz * cell;
                const float dx = wx - camera_pos.x;
                const float dz = wz - camera_pos.z;
                if (dx * dx + dz * dz > r2) {
                    continue;
                }
                const float clump = clump_at(wx, wz);
                const float keep = 0.20f + 0.80f * std::clamp((clump - 0.30f) / 0.40f, 0.0f, 1.0f);
                if (hash01(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(z),
                           salt + 31u + ku) > keep) {
                    continue;
                }
                const float wy = sampler_->height(wx, wz);
                if (wy < data_->config.sea_level + 0.3f) {
                    continue;
                }
                // Altura final en METROS (la instancia escala el modelo ~1.0).
                const float height = base_h * (0.75f + 0.7f * clump) * (0.75f + 0.5f * hash01(
                    static_cast<std::uint32_t>(x) * 7u + ku,
                    static_cast<std::uint32_t>(z) * 3u, salt + 9u));
                const float yaw = hash01(static_cast<std::uint32_t>(x) + ku,
                                         static_cast<std::uint32_t>(z), salt + 13u)
                                * 6.2831853f;
                const float green = riparian ? 1.05f : 1.0f;
                const float tint = (0.8f + 0.35f * hash01(
                    static_cast<std::uint32_t>(x),
                    static_cast<std::uint32_t>(z) + ku, salt + 21u))
                    * green * grass_light;
                // Cada mata se agosta por su cuenta: la ribera acaba en una
                // mezcla de matas verdes y secas, no en una línea.
                const bool drinks = hash01(static_cast<std::uint32_t>(x) + ku * 5u,
                                           static_cast<std::uint32_t>(z), salt + 41u) < watered;
                const glm::vec3 blade =
                    tint * glm::mix(green_tint, dry.tint, drinks ? 0.0f : dry.weight);
                inst.push_back(render::Instance{{wx, wy - 0.02f, wz, height},
                                                {blade.r, blade.g, blade.b, yaw}});
            }
        }
    }

    mesh_.emplace(model_.vertices, model_.indices, inst);
}

void GrassField::draw() const {
    if (mesh_) {
        mesh_->draw();
    }
}

} // namespace veg
