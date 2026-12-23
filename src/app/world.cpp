#include "app/world.h"

#include "terrain/coast.h"
#include "terrain/shore_waves.h"
#include "terrain/valley_fog.h"
#include "terrain/world_recipe.h"

#include <algorithm>
#include <cstdint>
#include <utility>
#include <vector>

namespace app {

void SeabedTexture::release() {
    if (id != 0) {
        glDeleteTextures(1, &id);
        id = 0;
    }
    if (clip_id != 0) {
        glDeleteTextures(1, &clip_id);
        clip_id = 0;
    }
}

void SeabedTexture::rebuild(const terrain::TerrainData& data) {
    release();
    constexpr int kRes = 2048;
    const int res = data.height.resolution();
    // r = calado CON SIGNO (negativo en tierra): el filtrado bilineal
    // interpola el cero entre texeles (orilla lisa, sin escalera de texel) y
    // el reflejo de la isla lee de aquí la cota del terreno. g = energía de
    // oleaje, b = tiempo de viaje de la ola hasta la orilla (terrain/shore_waves).
    const terrain::SeabedField field = terrain::compute_seabed_field(data, kRes);
    std::vector<float> texels(static_cast<size_t>(kRes) * kRes * 4, 0.0f);
    for (size_t i = 0; i < field.depth_m.size(); ++i) {
        texels[i * 4] = field.depth_m[i];
        texels[i * 4 + 1] = field.energy[i];
        texels[i * 4 + 2] = field.travel_s[i];
    }
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, kRes, kRes, 0, GL_RGBA, GL_FLOAT,
                 texels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    const terrain::WaterSurface surface = terrain::compute_water_surface(data);
    std::vector<std::uint8_t> clip(surface.quad_covered.size());
    for (size_t i = 0; i < clip.size(); ++i) {
        clip[i] = surface.quad_covered[i] != 0 ? 255 : 0;
    }
    glGenTextures(1, &clip_id);
    glBindTexture(GL_TEXTURE_2D, clip_id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, res - 1, res - 1, 0, GL_RED,
                 GL_UNSIGNED_BYTE, clip.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    constexpr float kNoClip[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, kNoClip);
    glBindTexture(GL_TEXTURE_2D, 0);
}

FogFieldTexture::FogFieldTexture(const terrain::TerrainData& data) {
    const terrain::ValleyFogField field = terrain::compute_valley_fog(data);
    if (field.res == 0) {
        return;
    }
    std::vector<float> texels(field.amount.size() * 2);
    for (size_t i = 0; i < field.amount.size(); ++i) {
        texels[i * 2] = field.floor_m[i];
        texels[i * 2 + 1] = field.amount[i];
    }
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RG32F, field.res, field.res);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, field.res, field.res, GL_RG, GL_FLOAT,
                    texels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
}

World::World(terrain::TerrainData&& ready)
    : data(std::move(ready)),
      sampler(data),
      ground(data, sampler),
      water(terrain::build_water_mesh(data)),
      sea(terrain::build_sea_plane(data.config.size_m, data.config.sea_level)),
      shore_sheet(terrain::build_shore_sheet(data)),
      plinth(terrain::build_domain_plinth(data)),
      vegetation(data, sampler),
      grass(data, sampler),
      fauna(data),
      fog_field(data) {
    seabed.rebuild(data);
    const terrain::WorldRecipe recipe = terrain::recipe_for(data.config.world);
    if (recipe.has_ocean && recipe.sim_margin > 0.0f) {
        open_sea = terrain::open_sea_halfplane(data.height, data.config.sea_level);
    }
}

float World::pose_height(const CameraPose& pose) const {
    const float ground_h =
        std::max(data.height.sample(pose.x, pose.z), data.config.sea_level);
    return ground_h + pose.alt;
}

} // namespace app
