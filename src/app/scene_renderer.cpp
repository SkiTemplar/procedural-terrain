#include "app/scene_renderer.h"

#include "app/world.h"
#include "render/camera.h"
#include "render/frustum.h"
#include "render/shadow_shaders.h"
#include "render/terrain_shaders.h"
#include "terrain/coast.h"
#include "terrain/mesher.h"
#include "terrain/shore_waves.h"
#include "terrain/world_recipe.h"
#include "ui/debug_ui.h"
#include "veg/veg_lod.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace app {

namespace {

// Cascadas de sombra del sol (CSM). 2048² por cascada en DEPTH32F (64 MB las
// cuatro); cubren 2.5 km de profundidad de vista, más allá manda la sombra
// precomputada por vértice.
constexpr int kShadowResolution = 2048;
constexpr float kShadowDistanceM = 2500.0f;
constexpr float kShadowLambda = 0.7f;
// Holgura vertical sobre el AABB del terreno: copas de árbol por encima de la
// cumbre más alta (el depth clamp ya cubre el resto).
constexpr float kCasterHeadroomM = 60.0f;
// Sesgos en texeles de cada cascada (escalan con su resolución en mundo):
// normal offset del receptor y sesgo de profundidad constante; el sesgo por
// pendiente lo pone glPolygonOffset en el pase de profundidad.
constexpr float kNormalOffsetTexels = 1.5f;
constexpr float kDepthBiasTexels = 1.0f;
constexpr float kSlopeBiasFactor = 2.0f;
// Franja de desvanecido de los árboles instanciados, en fracción de la
// distancia de dibujo: desde ahí encogen y el terreno pasa al dosel lejano.
constexpr float kVegFadeStartFrac = 0.70f;
// Niveles de detalle que pierde la vegetación al proyectar sombra en cada
// cascada: su texel ya mide más que el detalle que se quita.
constexpr std::array<int, render::kShadowCascadeCount> kVegShadowLodBias{0, 1, 2, 2};
// Cascadas (desde la cercana) en que matas y lianas proyectan sombra.
constexpr int kUnderstoryShadowCascades = 1;

// Fracción final de cada cascada en que el shader ya mezcla con la siguiente
// (smoothstep 0.85-1 de csm_visibility), con margen.
constexpr float kCascadeBlendFrac = 0.20f;

std::string indexed(const char* name, int i) {
    return std::string(name) + "[" + std::to_string(i) + "]";
}

// Viento de la vegetación: el dominante del mundo; sin él, una brisa fija.
void set_veg_wind_uniforms(const render::Shader& shader, const World& world, float time_s) {
    constexpr glm::vec2 kBreeze{0.8f, 0.6f};
    const glm::vec2 wind = world.data.wind;
    shader.set_float("u_time", time_s);
    shader.set_vec2("u_veg_wind", glm::dot(wind, wind) > 0.0f ? glm::normalize(wind) : kBreeze);
}

void set_veg_fade_uniforms(const render::Shader& shader, const ui::DebugState& state) {
    shader.set_float("u_veg_fade_start", kVegFadeStartFrac * state.veg_draw_distance);
    shader.set_float("u_veg_fade_end", state.veg_draw_distance);
}

// Desvanecido del sotobosque (kVegVert y kShadowVegVert): primera instancia
// del sotobosque, distancias y dosel lejano para leer la cobertura de copa.
void set_understory_uniforms(const render::Shader& shader, const World& world) {
    using Veg = veg::VegRenderer;
    shader.set_int("u_understory_first", static_cast<int>(world.vegetation.understory_first()));
    shader.set_vec4("u_under_fade", {Veg::kUnderstoryFade.closed_start, Veg::kUnderstoryFade.closed_end,
                                     Veg::kUnderstoryFade.far_start, Veg::kUnderstoryFade.far_end});
    shader.set_float("u_terrain_half", world.data.config.size_m * 0.5f);
}

glm::vec3 to_vec3(const std::array<float, 3>& v) {
    return {v[0], v[1], v[2]};
}

// Cielo de la receta del mundo (dispersión, disco solar, nubes de agua y luz
// de exterior). Sin mundo cargado, el de la Tierra.
terrain::SkyParams sky_of(const World* world) {
    if (world == nullptr) {
        return terrain::SkyParams{};
    }
    terrain::SkyParams sky = terrain::recipe_for(world->data.config.world).sky;
    sky.open_sea = {world->open_sea.x, world->open_sea.y, world->open_sea.z};
    return sky;
}

void set_sky_uniforms(const render::Shader& shader, const terrain::SkyParams& sky,
                      const ui::DebugState& state) {
    shader.set_float("u_fog_density", state.fog_density * sky.valley_fog);
    shader.set_float("u_rayleigh_scale", sky.rayleigh_scale);
    shader.set_vec3("u_mie_scat", to_vec3(sky.aerosol_scatter_per_m));
    shader.set_vec3("u_mie_ext", to_vec3(sky.aerosol_extinction_per_m));
    shader.set_float("u_mie_scale_height", sky.aerosol_scale_height_m);
    shader.set_float("u_mie_g", sky.aerosol_g);
    shader.set_float("u_sun_angular_radius", sky.sun_angular_radius_rad);
    shader.set_float("u_water_clouds", sky.water_clouds);
    shader.set_vec3("u_ambient_sky_rgb", to_vec3(sky.ambient_sky_rgb));
    shader.set_vec3("u_ambient_ground_rgb", to_vec3(sky.ambient_ground_rgb));
    shader.set_vec3("u_sun_rgb", to_vec3(sky.sun_rgb));
    shader.set_vec3("u_horizon_ground", to_vec3(sky.horizon_ground_rgb));
    shader.set_vec3("u_open_sea", to_vec3(sky.open_sea));
    shader.set_int("u_hdr_output", state.finish.any() ? 1 : 0);
}

void set_common_uniforms(const render::Shader& shader, const render::Camera& camera,
                         float aspect, const ui::DebugState& state, float airless,
                         const terrain::SkyParams& sky) {
    shader.set_mat4("u_view", camera.view());
    shader.set_mat4("u_proj", camera.proj(aspect));
    shader.set_vec3("u_sun_dir", state.sun_dir());
    shader.set_vec3("u_camera_pos", camera.position);
    shader.set_float("u_airless", airless);
    set_sky_uniforms(shader, sky, state);
}

// 1 si el mundo no tiene atmósfera (cielo negro, sin bruma ni nubes).
float airless_of(const World* world) {
    return world && !terrain::recipe_for(world->data.config.world).has_atmosphere ? 1.0f
                                                                                  : 0.0f;
}

// Relieve que refleja el mar: cumbre (corta la marcha del rayo) y líneas de
// nieve y de bosque con la misma regla que la paleta del terreno.
void set_land_uniforms(const render::Shader& shader, const terrain::TerrainData& data) {
    shader.set_float("u_land_top", data.max_height_m + 10.0f);
    shader.set_float("u_snow_line",
                     data.snow_line_m > 0.0f ? data.snow_line_m : data.config.snow_line_m);
    shader.set_float("u_tree_line",
                     std::max(data.treeline_m > 0.0f ? data.treeline_m
                                                     : data.config.treeline_m,
                              1.0f));
}

} // namespace

SceneRenderer::SceneRenderer()
    : terrain_shader_(render::kTerrainVert, render::kTerrainFrag),
      depth_terrain_shader_(render::kDepthTerrainVert, render::kShadowFrag),
      veg_shader_(render::kVegVert, render::kVegFrag),
      grass_shader_(render::kGrassVert, render::kGrassFrag),
      fauna_shader_(fauna::make_shader()),
      water_shader_(render::kWaterVert, render::kWaterFrag),
      sky_shader_(render::kSkyVert, render::kSkyFrag),
      shadow_terrain_shader_(render::kShadowTerrainVert, render::kShadowFrag),
      shadow_veg_shader_(render::kShadowVegVert, render::kShadowFrag),
      shadow_map_(kShadowResolution) {
    glGenVertexArrays(1, &sky_vao_);
}

SceneRenderer::~SceneRenderer() {
    glDeleteVertexArrays(1, &sky_vao_);
}

void SceneRenderer::draw(World* world, const render::Camera& camera, float aspect,
                         ui::DebugState& state, float time_s, int max_rebuilds) {
    timer_.begin_frame();
    if (!state.finish.any()) {
        draw_scene(world, camera, aspect, state, time_s, max_rebuilds);
        return;
    }
    post_.begin_scene();
    draw_scene(world, camera, aspect, state, time_s, max_rebuilds);
    timer_.begin(render::GpuPass::Finish);
    render::FinishView view;
    view.view = camera.view();
    view.proj = camera.proj(aspect);
    view.camera_pos = camera.position;
    view.camera_forward = camera.forward();
    if (world) {
        view.grade = render::grade_for(world->data.config.world);
        view.fog_field = world->fog_field.id;
        view.domain_half_m = world->data.config.size_m * 0.5f;
        view.ground_fog = sky_of(world).valley_fog;
    }
    view.set_sky = [&](const render::Shader& shader) {
        shader.set_vec3("u_sun_dir", state.sun_dir());
        shader.set_float("u_airless", airless_of(world));
        set_sky_uniforms(shader, sky_of(world), state);
    };
    view.set_shadows = [&](const render::Shader& shader) {
        set_shadow_uniforms(shader, camera, world != nullptr && state.csm_shadows);
        shadow_map_.bind_texture(PT_SHADOW_MAP_UNIT);
    };
    post_.finish(state.finish, view);
    timer_.end();
}

void SceneRenderer::draw_scene(World* world, const render::Camera& camera, float aspect,
                               ui::DebugState& state, float time_s, int max_rebuilds) {
    terrain_stats_ = {};
    const float airless = airless_of(world);
    const terrain::SkyParams sky = sky_of(world);
    const glm::vec3 clear = kSkyColor * (1.0f - airless);
    glClearColor(clear.r, clear.g, clear.b, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    draw_sky(camera, aspect, state, airless, sky);

    glPolygonMode(GL_FRONT_AND_BACK, state.wireframe ? GL_LINE : GL_FILL);
    if (world) {
        world->ground.update(camera.position, camera.proj(aspect) * camera.view(),
                             max_rebuilds);
        state.visible_chunks = world->ground.visible_count();
        state.total_chunks = world->ground.total_chunks();
        {
            const auto& vc = world->vegetation.counts();
            state.veg_counts[0] = vc.pines;
            state.veg_counts[1] = vc.broadleafs;
            state.veg_counts[2] = vc.rocks;
            state.veg_counts[3] = vc.tufts;
            state.veg_counts[4] = vc.bushes;
            state.veg_counts[5] = vc.logs;
        }

        world->vegetation.reset_stats();
        // Recorte por oclusión de la vegetación en dos pasadas: la
        // profundidad del fotograma anterior predice y la de este corrige.
        GLint viewport[4] = {0, 0, 0, 0};
        glGetIntegerv(GL_VIEWPORT, viewport);
        occlusion_.begin_frame(camera.proj(aspect) * camera.view(), camera.position,
                               camera.forward(), viewport[2], viewport[3]);
        world->vegetation.set_occlusion(&occlusion_);
        // El dosel lejano también lo leen la vegetación y sus sombras
        // (cobertura de copa sobre el sotobosque).
        world->vegetation.bind_canopy(PT_CANOPY_UNIT);
        if (state.csm_shadows) {
            render_shadows(*world, camera, aspect, state, time_s);
        }
        shadow_map_.bind_texture(PT_SHADOW_MAP_UNIT);

        // Profundidad del terreno antes que nada: los árboles que tapa una
        // ladera se descartan (y el recorte por oclusión la ve), y el color
        // del terreno, que va después, solo se calcula donde ninguna copa lo
        // tapa. En una selva cerrada es casi todo el suelo. Desde tan alto que
        // no se dibuja ningún árbol no ahorra nada y se salta.
        const bool depth_first =
            veg::distance_to_aabb(camera.position, world->ground.bounds_min(),
                                  world->ground.bounds_max()) < state.veg_draw_distance;
        if (depth_first) {
            depth_terrain_shader_.use();
            depth_terrain_shader_.set_mat4("u_view", camera.view());
            depth_terrain_shader_.set_mat4("u_proj", camera.proj(aspect));
            timer_.begin(render::GpuPass::Terrain);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            world->ground.draw_visible();
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            timer_.end();
        }

        veg_shader_.use();
        set_common_uniforms(veg_shader_, camera, aspect, state, airless, sky);
        set_shadow_uniforms(veg_shader_, camera, state.csm_shadows);
        veg_shader_.set_float("u_smooth_blend", 0.0f);
        veg_shader_.set_int("u_smooth_shading", 0);
        veg_shader_.set_float("u_sea_level", -1.0e6f);
        veg_shader_.set_int("u_detail_enabled", 0);
        veg_shader_.set_float("u_sharp_relief", 0.0f);
        veg_shader_.set_float("u_sand_ripples", 0.0f);
        set_veg_fade_uniforms(veg_shader_, state);
        set_understory_uniforms(veg_shader_, *world);
        set_veg_wind_uniforms(veg_shader_, *world, time_s);
        timer_.begin(render::GpuPass::Veg);
        world->vegetation.draw(render::Frustum(camera.proj(aspect) * camera.view()),
                               camera.position, state.veg_draw_distance);
        timer_.end();

        const terrain::WorldRecipe recipe = terrain::recipe_for(world->data.config.world);
        terrain_shader_.use();
        set_common_uniforms(terrain_shader_, camera, aspect, state, airless, sky);
        set_shadow_uniforms(terrain_shader_, camera, state.csm_shadows);
        terrain_shader_.set_float("u_smooth_blend", 1.0f);
        terrain_shader_.set_int("u_smooth_shading", state.smooth_shading ? 1 : 0);
        terrain_shader_.set_float("u_sea_level", world->data.config.sea_level);
        terrain_shader_.set_float("u_sharp_relief", recipe.sharp_normals ? 1.0f : 0.0f);
        terrain_shader_.set_float("u_sand_ripples", recipe.aeolian_sand ? 1.0f : 0.0f);
        // Con aire y sin plantas que lo sujeten, el viento se lleva el fino.
        const bool stony = recipe.aeolian_sand || (recipe.has_atmosphere && !recipe.has_life);
        terrain_shader_.set_float("u_stony_ground", stony ? 1.0f : 0.0f);
        // Pradera: los mundos verdes sin capas de color ni selva cerrada.
        const bool open_soil = recipe.has_life && !recipe.aeolian_sand && !recipe.graded_rivers;
        const bool turf = open_soil && world->data.strata.empty();
        terrain_shader_.set_float("u_turf", turf ? 1.0f : 0.0f);
        terrain_shader_.set_float("u_soil_grain", open_soil ? 1.0f : 0.0f);
        const float w_rad = world->data.config.wind_dir_deg * 0.01745329f;
        terrain_shader_.set_vec3("u_wind_dir", {std::cos(w_rad), 0.0f, std::sin(w_rad)});
        set_veg_fade_uniforms(terrain_shader_, state);
        world->vegetation.bind_canopy(PT_CANOPY_UNIT);
        world->ground.bind_detail_textures(terrain_shader_, state.detail_textures,
                                           state.detail_texture_intensity);
        timer_.begin(render::GpuPass::Terrain);
        glDepthFunc(GL_LEQUAL);
        terrain_stats_.triangles += world->ground.draw_visible();
        glDepthFunc(GL_LESS);
        if (world->plinth) {
            // Zócalo vertical de diorama: normal geométrica de la pared, sin
            // dosel, ni texturas de suelo, ni sombras CSM proyectadas encima.
            terrain_shader_.set_float("u_smooth_blend", 0.0f);
            terrain_shader_.set_int("u_smooth_shading", 0);
            terrain_shader_.set_int("u_detail_enabled", 0);
            terrain_shader_.set_int("u_layers_enabled", 0);
            terrain_shader_.set_int("u_csm_enabled", 0);
            terrain_shader_.set_float("u_sand_ripples", 0.0f);
            const GLboolean culled = glIsEnabled(GL_CULL_FACE);
            glDisable(GL_CULL_FACE);
            world->plinth->draw();
            if (culled) {
                glEnable(GL_CULL_FACE);
            }
        }
        timer_.end();

        // Césped del LOD cercano: shader propio con viento + desvanecido
        // por distancia (encoge la altura entre 70 y 104 m → sin pop al
        // repoblar el disco alrededor de la cámara).
        grass_shader_.use();
        set_common_uniforms(grass_shader_, camera, aspect, state, airless, sky);
        set_shadow_uniforms(grass_shader_, camera, state.csm_shadows);
        grass_shader_.set_float("u_time", time_s);
        grass_shader_.set_float("u_grass_fade_start", 70.0f);
        grass_shader_.set_float("u_grass_fade_end", 104.0f);
        world->grass.update(camera.position);
        timer_.begin(render::GpuPass::Grass);
        world->grass.draw();
        timer_.end();

        // Profundidad de lo opaco para el fotograma siguiente, si la segunda
        // pasada de la vegetación no la ha capturado ya.
        timer_.begin(render::GpuPass::HiZ);
        occlusion_.end_frame();
        timer_.end();

        // Fauna después de capturar la profundidad: un ave no oculta copas.
        fauna_shader_.use();
        set_common_uniforms(fauna_shader_, camera, aspect, state, airless, sky);
        set_shadow_uniforms(fauna_shader_, camera, state.csm_shadows);
        timer_.begin(render::GpuPass::Fauna);
        world->fauna.draw(fauna_shader_, render::Frustum(camera.proj(aspect) * camera.view()),
                          camera.position, time_s);
        timer_.end();

        timer_.begin(render::GpuPass::Water);
        draw_water(*world, camera, aspect, state, time_s);
        timer_.end();
    }
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
}

// Tramo del frustum de la cámara cuyos píxeles muestrean la cascada i: su
// rango de profundidad de vista más la franja final de la anterior, donde
// csm_visibility mezcla las dos.
glm::mat4 SceneRenderer::receiver_slice(const render::Camera& camera, float aspect, int i) const {
    const render::ShadowCascade& c = cascades_[static_cast<size_t>(i)];
    float near_m = render::Camera::kNear;
    if (i > 0) {
        const render::ShadowCascade& prev = cascades_[static_cast<size_t>(i - 1)];
        near_m = std::max(near_m, prev.split_far
                                      - kCascadeBlendFrac * (prev.split_far - prev.split_near));
    }
    const float far_m = std::max(c.split_far, near_m + 1.0f);
    return glm::perspective(glm::radians(render::Camera::kFovDeg), aspect, near_m, far_m)
         * camera.view();
}

// Pase de profundidad del sol, una vez por cascada. Proyectan el terreno (con
// el LOD de la cámara) y la vegetación instanciada, cada uno recortado contra
// el volumen ortográfico de la cascada y no contra el frustum de la cámara:
// una ladera o un árbol fuera de pantalla también sombrea lo visible. El
// depth clamp aplasta al plano cercano lo que quede delante (sombra correcta).
void SceneRenderer::render_shadows(World& world, const render::Camera& camera, float aspect,
                                   const ui::DebugState& state, float time_s) {
    GLint prev_fbo = 0;
    GLint prev_viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prev_fbo);
    glGetIntegerv(GL_VIEWPORT, prev_viewport);

    render::CascadeSetup setup;
    setup.fov_y_rad = glm::radians(render::Camera::kFovDeg);
    setup.aspect = aspect;
    setup.near_m = render::Camera::kNear;
    setup.shadow_distance_m = kShadowDistanceM;
    setup.lambda = kShadowLambda;
    setup.resolution = shadow_map_.resolution();
    const glm::vec3 headroom{0.0f, kCasterHeadroomM, 0.0f};
    cascades_ = render::fit_cascades(setup, camera.position, camera.forward(), state.sun_dir(),
                                     world.ground.bounds_min(),
                                     world.ground.bounds_max() + headroom);

    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glEnable(GL_DEPTH_CLAMP);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(kSlopeBiasFactor, 0.0f);
    for (int i = 0; i < render::kShadowCascadeCount; ++i) {
        const render::ShadowCascade& c = cascades_[static_cast<size_t>(i)];
        // Volumen del sol de la cascada, sin lo que no sombrea ningún píxel
        // que la lea (tramo de receptores) hasta el suelo más bajo del mundo.
        const render::Frustum light = render::Frustum(c.light_vp).with_shadow_receivers(
            render::Frustum(receiver_slice(camera, aspect, i)), state.sun_dir(),
            world.ground.bounds_min().y);
        shadow_map_.begin_cascade(i);

        timer_.begin(render::GpuPass::ShadowTerrain);
        shadow_terrain_shader_.use();
        shadow_terrain_shader_.set_mat4("u_light_vp", c.light_vp);
        terrain_stats_.shadow_triangles += world.ground.draw(light);
        timer_.end();

        shadow_veg_shader_.use();
        shadow_veg_shader_.set_mat4("u_light_vp", c.light_vp);
        shadow_veg_shader_.set_vec3("u_camera_pos", camera.position);
        set_veg_fade_uniforms(shadow_veg_shader_, state);
        set_understory_uniforms(shadow_veg_shader_, world);
        set_veg_wind_uniforms(shadow_veg_shader_, world, time_s);
        timer_.begin(render::GpuPass::ShadowVeg);
        world.vegetation.draw_casters(light, camera.position,
                                      state.veg_draw_distance,
                                      kVegShadowLodBias[static_cast<std::size_t>(i)],
                                      i < kUnderstoryShadowCascades);
        timer_.end();
    }
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_DEPTH_CLAMP);
    glPolygonMode(GL_FRONT_AND_BACK, state.wireframe ? GL_LINE : GL_FILL);

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prev_fbo));
    glViewport(prev_viewport[0], prev_viewport[1], prev_viewport[2], prev_viewport[3]);
}

// Uniforms de recepción de la CSM. Los sesgos se pasan ya en las unidades del
// shader: normal offset en metros y sesgo de profundidad en [0,1] del depth
// ortográfico (lineal: metros / recorrido del rango del sol).
void SceneRenderer::set_shadow_uniforms(const render::Shader& shader,
                                        const render::Camera& camera, bool enabled) const {
    shader.set_int("u_csm_enabled", enabled ? 1 : 0);
    shader.set_vec3("u_cam_forward", camera.forward());
    for (int i = 0; i < render::kShadowCascadeCount; ++i) {
        const render::ShadowCascade& c = cascades_[static_cast<size_t>(i)];
        shader.set_mat4(indexed("u_csm_vp", i).c_str(), c.light_vp);
        shader.set_float(indexed("u_csm_split", i).c_str(), c.split_far);
        shader.set_float(indexed("u_csm_offset", i).c_str(), kNormalOffsetTexels * c.texel_m);
        shader.set_float(indexed("u_csm_bias", i).c_str(),
                         kDepthBiasTexels * c.texel_m / std::max(c.depth_range_m, 1.0f));
    }
}

// Pase de cielo (C4-L4): dispersión Rayleigh + Mie y disco solar a pantalla
// completa, sin depth (el mundo se pinta encima). Siempre relleno, aunque el modo wireframe
// esté activo — el cielo no es malla que inspeccionar.
void SceneRenderer::draw_sky(const render::Camera& camera, float aspect,
                             const ui::DebugState& state, float airless,
                             const terrain::SkyParams& sky) {
    glDisable(GL_DEPTH_TEST);
    sky_shader_.use();
    const glm::mat4 view_rot = glm::mat4(glm::mat3(camera.view()));
    sky_shader_.set_mat4("u_inv_vp", glm::inverse(camera.proj(aspect) * view_rot));
    sky_shader_.set_vec3("u_sun_dir", state.sun_dir());
    sky_shader_.set_vec3("u_camera_pos", camera.position);
    sky_shader_.set_float("u_airless", airless);
    set_sky_uniforms(sky_shader_, sky, state);
    glBindVertexArray(sky_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glEnable(GL_DEPTH_TEST);
}

// Agua después del terreno. Mezcla de DOBLE FUENTE: destino·T (transmitancia
// por canal del lecho ya pintado, Beer-Lambert) + radiancia que añade el agua
// — el rojo se apaga antes que el azul, cosa que un alpha escalar no puede.
void SceneRenderer::draw_water(World& world, const render::Camera& camera,
                               float aspect, const ui::DebugState& state,
                               float time_s) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_SRC1_COLOR);
    water_shader_.use();
    set_common_uniforms(water_shader_, camera, aspect, state, airless_of(&world),
                        sky_of(&world));
    water_shader_.set_float("u_time", time_s);
    water_shader_.set_float("u_river_sediment",
                            terrain::recipe_for(world.data.config.world).river_sediment);
    water_shader_.set_float("u_domain_half", world.data.config.size_m * 0.5f);
    // C4-W4: el oleaje viaja con la rosa de vientos. wind_dir_deg es DE dónde
    // sopla (brújula: 0 = del norte = -z); las olas van al sentido contrario.
    const float wr = world.data.config.wind_dir_deg * 3.14159265f / 180.0f;
    water_shader_.set_vec3("u_wave_dir", {-std::sin(wr), 0.0f, std::cos(wr)});
    water_shader_.set_float("u_wind_focus", world.data.config.wind_focus);
    water_shader_.set_float("u_wave_hmax", terrain::kOpenSeaWaveHeightM);
    water_shader_.set_float("u_breaker_index", terrain::kBreakerIndex);
    water_shader_.set_float("u_sea_level", world.data.config.sea_level);
    water_shader_.set_float("u_wave_period", terrain::kShoreWavePeriodS);
    water_shader_.set_float("u_travel_cap", terrain::kShoreTravelCapS);
    water_shader_.set_int("u_seabed", 0);
    set_land_uniforms(water_shader_, world.data);
    water_shader_.set_int("u_sea_clip", 1);
    // Copas de la ribera que refleja el agua interior.
    world.vegetation.bind_canopy(PT_CANOPY_UNIT);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, world.seabed.clip_id);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, world.seabed.id);
    // Un recorte de tierra firme no tiene mar: solo su agua interior.
    if (terrain::recipe_for(world.data.config.world).has_ocean) {
        water_shader_.set_int("u_is_sea", 1);
        // El faldón del mar llega a 200 km, mucho más allá del plano lejano:
        // con depth clamp no se recorta (su profundidad satura a 1, de ahí
        // LEQUAL frente al borrado a 1) y el mar alcanza el horizonte bajo la
        // bruma.
        glEnable(GL_DEPTH_CLAMP);
        glDepthFunc(GL_LEQUAL);
        world.sea.draw();
        glDepthFunc(GL_LESS);
        glDisable(GL_DEPTH_CLAMP);
        if (world.shore_sheet) {
            water_shader_.set_int("u_is_sea", 2);
            world.shore_sheet->draw();
        }
    }
    water_shader_.set_int("u_is_sea", 0);
    if (world.water) {
        world.water->draw();
    }
    glDisable(GL_BLEND);
}

} // namespace app
