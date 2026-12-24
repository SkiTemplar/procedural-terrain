cmake_minimum_required(VERSION 3.21)
# CMP0184: los runtime checks de MSVC (/RTC1) pasan a ser una propiedad por
# target (MSVC_RUNTIME_CHECKS), para poder quitarlos de terrain_gen en Debug.
if (POLICY CMP0184)
    cmake_policy(SET CMP0184 NEW)
endif ()
project(ProceduralTerrain CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(glfw3 CONFIG REQUIRED)
find_package(glad CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_path(Stb_INCLUDE_DIR stb_image.h REQUIRED)
find_package(OpenGL REQUIRED)

# Pipeline de generación: sin dependencias de OpenGL, testeable en aislamiento.
add_library(terrain_gen STATIC
        src/terrain/noise.cpp
        src/terrain/heightfield.cpp
        src/terrain/erosion.cpp
        src/terrain/hydrology.cpp
        src/terrain/riverscape.cpp
        src/terrain/torrent_section.cpp
        src/terrain/river_mouth.cpp
        src/terrain/coast.cpp
        src/terrain/biome.cpp
        src/terrain/biome_field.cpp
        src/terrain/ecology.cpp
        src/terrain/ecology_report.cpp
        src/terrain/generator.cpp
        src/terrain/detail.cpp
        src/terrain/lem.cpp
        src/terrain/lithosol.cpp
        src/terrain/landform_stats.cpp
        src/terrain/rockfall.cpp
        src/terrain/preset.cpp
        src/terrain/water_flow.cpp
        src/terrain/water_metrics.cpp
        src/terrain/water_surface.cpp
        src/terrain/shore_waves.cpp
        src/terrain/river_ribbon.cpp
        src/terrain/world_cache.cpp
        src/terrain/unreal_export.cpp
        src/terrain/impacts.cpp
        src/terrain/barren.cpp
        src/terrain/strata.cpp
        src/terrain/crop_window.cpp
        src/terrain/lake_fill.cpp
        src/terrain/worlds/canyon.cpp
        src/terrain/worlds/dunes.cpp
        src/terrain/aeolian.cpp
        src/terrain/aeolian_fine.cpp
        src/terrain/aeolian_metrics.cpp
        src/terrain/worlds/moon.cpp
        src/terrain/worlds/volcano.cpp
        src/terrain/volcanism.cpp
        src/terrain/volcano_erosion.cpp
        src/terrain/volcano_history.cpp
        src/terrain/worlds/mars.cpp
        src/terrain/worlds/jungle.cpp
        src/terrain/meander.cpp
        src/terrain/floodplain.cpp
        src/terrain/floodplain_streams.cpp
        src/terrain/worlds/fjord.cpp
        src/terrain/glacial.cpp
        src/terrain/foredune.cpp
        src/terrain/valley_fog.cpp
        src/terrain/palette.cpp
        src/terrain/regolith_palette.cpp
)
target_include_directories(terrain_gen PUBLIC src)
target_link_libraries(terrain_gen PUBLIC glm::glm nlohmann_json::nlohmann_json)

add_executable(ProceduralTerrain
        src/main.cpp
        src/app/world.cpp
        src/app/scene_renderer.cpp
        src/app/camera_path.cpp
        src/app/offscreen.cpp
        src/core/window.cpp
        src/core/input.cpp
        src/render/shader.cpp
        src/render/camera.cpp
        src/render/mesh.cpp
        src/render/instanced_mesh.cpp
        src/render/terrain_texture_data.cpp
        src/render/terrain_normal_map.cpp
        src/render/terrain_textures.cpp
        src/render/shadow_cascades.cpp
        src/render/shadow_map.cpp
        src/render/post_process.cpp
        src/terrain/mesher.cpp
        src/terrain/chunked_terrain.cpp
        src/terrain/faceted_mesh.cpp
        src/veg/models.cpp
        src/veg/model_loader.cpp
        src/veg/species_registry.cpp
        src/veg/veg_renderer.cpp
        src/veg/canopy_layer.cpp
        src/veg/ejecta_blocks.cpp
        src/veg/shore_plants.cpp
        src/veg/grass_field.cpp
        src/fauna/habitat.cpp
        src/fauna/flight_path.cpp
        src/fauna/flocks.cpp
        src/fauna/flock_placement.cpp
        src/fauna/fauna_renderer.cpp
        src/player/controller.cpp
        src/ui/debug_ui.cpp
        src/ui/field_maps.cpp
)

target_include_directories(ProceduralTerrain PRIVATE src)
target_include_directories(ProceduralTerrain PRIVATE ${Stb_INCLUDE_DIR})

# GLFW no debe incluir los headers de GL: los aporta glad.
target_compile_definitions(ProceduralTerrain PRIVATE GLFW_INCLUDE_NONE)

target_link_libraries(ProceduralTerrain PRIVATE
        terrain_gen
        glfw
        glad::glad
        imgui::imgui
        OpenGL::GL
)

if (MSVC)
    target_compile_options(ProceduralTerrain PRIVATE /W4)
    target_compile_options(terrain_gen PRIVATE /W4)
    # La generación optimizada también en Debug: 4096² tardaba ~150 s. /O2 es
    # incompatible con /RTC1, que se quita solo de este target. El resultado
    # es bit a bit igual (mismo /fp:precise); lo vigila Golden.*.
    set_property(TARGET terrain_gen PROPERTY MSVC_RUNTIME_CHECKS "")
    target_compile_options(terrain_gen PRIVATE $<$<CONFIG:Debug>:/O2 /Ob2>)
else ()
    target_compile_options(ProceduralTerrain PRIVATE -Wall -Wextra)
    target_compile_options(terrain_gen PRIVATE -Wall -Wextra)
endif ()

# Tests del pipeline de generación
enable_testing()
find_package(GTest CONFIG REQUIRED)
find_package(glslang CONFIG REQUIRED)

add_executable(terrain_tests
        tests/terrain_tests.cpp
        tests/golden_tests.cpp
        tests/rockfall_tests.cpp
        tests/ecology_tests.cpp
        tests/biome_tests.cpp
        tests/water_tests.cpp
        tests/agua_t3_tests.cpp
        tests/ground_layers_tests.cpp
        tests/terrain_texture_tests.cpp
        tests/camera_path_tests.cpp
        tests/world_cache_tests.cpp
        tests/shadow_cascade_tests.cpp
        tests/canopy_tests.cpp
        tests/ejecta_blocks_tests.cpp
        tests/shore_plants_tests.cpp
        tests/foredune_tests.cpp
        tests/model_loader_tests.cpp
        tests/world_recipe_tests.cpp
        tests/world_audit.cpp
        tests/world_audit_tests.cpp
        tests/fauna_tests.cpp
        tests/valley_fog_tests.cpp
        tests/worlds/canyon_tests.cpp
        tests/worlds/dunes_tests.cpp
        tests/worlds/moon_tests.cpp
        tests/worlds/volcano_tests.cpp
        tests/worlds/mars_tests.cpp
        tests/worlds/jungle_tests.cpp
        tests/worlds/fjord_tests.cpp
        src/veg/canopy_layer.cpp
        src/veg/ejecta_blocks.cpp
        src/veg/shore_plants.cpp
        src/veg/model_loader.cpp
        src/fauna/habitat.cpp
        src/fauna/flight_path.cpp
        src/fauna/flocks.cpp
        src/fauna/flock_placement.cpp
        src/app/camera_path.cpp
        src/render/shadow_cascades.cpp
        src/render/terrain_texture_data.cpp
        src/render/terrain_normal_map.cpp
)
target_link_libraries(terrain_tests PRIVATE
        terrain_gen
        GTest::gtest_main
        glslang::glslang
        glslang::glslang-default-resource-limits
)
# Ruta de los assets para los tests que los usan (se saltan si no están):
# no dependen del directorio de trabajo de ctest.
target_compile_definitions(terrain_tests PRIVATE
        PT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
        PT_PRESET_DIR="${PROJECT_SOURCE_DIR}/presets")

include(GoogleTest)
gtest_discover_tests(terrain_tests)
