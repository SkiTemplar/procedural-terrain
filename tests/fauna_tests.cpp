#include "fauna/fauna_shaders.h"
#include "fauna/flocks.h"
#include "fauna/habitat.h"
#include "fauna/species.h"
#include "terrain/generator.h"
#include "terrain/preset.h"
#include "terrain/world_cache.h"
#include "terrain/world_recipe.h"
#include "veg/model_loader.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace {

using fauna::Flock;
using fauna::Pose;
using fauna::Species;
using terrain::Biome;
using terrain::TerrainData;
using terrain::WorldKind;

constexpr double kFrameS = 1.0 / 60.0;

TerrainData blank_world(WorldKind kind, Biome biome, int res, float size_m) {
    TerrainData d;
    d.config.world = kind;
    d.config.size_m = size_m;
    d.config.resolution = res;
    d.config.seed = 77;
    d.height = terrain::Heightfield(res, size_m);
    const std::size_t n = static_cast<std::size_t>(res) * static_cast<std::size_t>(res);
    d.hydrology.water_level.assign(n, std::numeric_limits<float>::quiet_NaN());
    d.forest_density.assign(n, 0.0f);
    d.wave_energy.assign(n, 0.0f);
    d.biome.assign(n, biome);
    return d;
}

template <typename Fn>
void for_each_sample(TerrainData& d, Fn&& fn) {
    const int res = d.height.resolution();
    for (int z = 0; z < res; ++z) {
        for (int x = 0; x < res; ++x) {
            fn(static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                   + static_cast<std::size_t>(x),
               d.height.world_x(x), d.height.world_z(z), d.height.at(x, z));
        }
    }
}

// Llanura ondulada con un río de 130 m que serpentea, selva cerrada y claros.
TerrainData jungle_world(WorldKind kind = WorldKind::Jungle, Biome biome = Biome::Rainforest) {
    TerrainData d = blank_world(kind, biome, 513, 5000.0f);
    for_each_sample(d, [&](std::size_t i, float x, float z, float& h) {
        h = 110.0f + 14.0f * std::sin(x * 0.004f) * std::cos(z * 0.005f);
        const float axis = 350.0f * std::sin(x * 0.0025f);
        if (std::abs(z - axis) < 65.0f) {
            h = 90.0f;
            d.hydrology.water_level[i] = 95.0f;
        } else {
            const bool clearing = std::sin(x * 0.011f) * std::sin(z * 0.013f) > 0.8f;
            d.forest_density[i] = clearing ? 0.0f : 0.9f;
        }
    });
    return d;
}

// Isla cónica con acantilado al oeste y playa al este.
TerrainData island_world() {
    TerrainData d = blank_world(WorldKind::Island, Biome::Steppe, 513, 6000.0f);
    for_each_sample(d, [&](std::size_t i, float x, float z, float& h) {
        const float r = std::hypot(x, z);
        h = std::max((1300.0f - r) * 0.12f, -60.0f);
        if (x < 0.0f && h > 0.0f) {
            h += 70.0f;
        }
        d.wave_energy[i] = std::abs(r - 1300.0f) < 60.0f ? 0.8f : 0.0f;
    });
    return d;
}

struct Population {
    fauna::HabitatGrid habitat;
    std::vector<Flock> flocks;

    explicit Population(const TerrainData& d) : habitat(d), flocks(fauna::place_flocks(d, habitat)) {
        // Unas mariposas junto al centro, con las mismas garantías.
        fauna::Butterflies(d, habitat).gather({0.0f, 0.0f, 0.0f}, 700.0f, flocks);
    }

    int count(Species s) const {
        return static_cast<int>(std::count_if(flocks.begin(), flocks.end(),
                                              [s](const Flock& f) { return f.species == s; }));
    }
};

std::size_t sample_index(const TerrainData& d, float x, float z) {
    const auto cell = [&](float w) {
        return std::clamp(static_cast<int>(std::lround((w + 0.5f * d.height.size())
                                                       / d.height.cell_size())),
                          0, d.height.resolution() - 1);
    };
    return static_cast<std::size_t>(cell(z)) * static_cast<std::size_t>(d.height.resolution())
         + static_cast<std::size_t>(cell(x));
}

// Superficie bajo el ave: terreno, agua o mar.
float ground_below(const TerrainData& d, const glm::vec3& p) {
    float y = std::max(d.height.sample(p.x, p.z), -1000.0f);
    const float water = d.hydrology.water_level[sample_index(d, p.x, p.z)];
    if (!std::isnan(water)) {
        y = std::max(y, water);
    }
    return terrain::recipe_for(d.config.world).has_ocean ? std::max(y, d.config.sea_level) : y;
}

// Tiempo en dar una vuelta completa a la ruta (o un rato largo sin ruta).
double tour_s(const Flock& f) {
    return f.path.empty() ? 400.0
                          : f.path.length() / static_cast<double>(fauna::traits(f.species).speed_mps);
}

void expect_clear_of_relief(const TerrainData& d) {
    const Population world(d);
    ASSERT_FALSE(world.flocks.empty());
    for (const Flock& f : world.flocks) {
        for (int i = 0; i < f.count; ++i) {
            for (double t = 0.0; t < tour_s(f); t += 0.7) {
                const Pose p = fauna::pose(f, i, t);
                const bool canopy = f.species != Species::Morpho
                                 && d.forest_density[sample_index(d, p.position.x, p.position.z)] > 0.0f;
                const float floor = ground_below(d, p.position) + (canopy ? fauna::kCanopyHeightM : 0.0f);
                ASSERT_GT(p.position.y, floor + 0.5f)
                    << fauna::traits(f.species).asset << " t=" << t;
                ASSERT_LE(glm::distance(p.position, f.center), f.radius + 0.5f)
                    << fauna::traits(f.species).asset << " fuera de su esfera";
            }
        }
    }
}

TEST(Fauna, MismaSemillaMismasPoses) {
    const TerrainData d = jungle_world();
    const Population a(d);
    const Population b(d);
    ASSERT_EQ(a.flocks.size(), b.flocks.size());
    for (std::size_t k = 0; k < a.flocks.size(); ++k) {
        // b se consulta en otro orden: la pose no depende de llamadas previas.
        (void)fauna::pose(b.flocks[k], 0, 512.0);
        const Pose p = fauna::pose(a.flocks[k], 0, 33.4);
        const Pose q = fauna::pose(b.flocks[k], 0, 33.4);
        EXPECT_EQ(p.position, q.position);
        EXPECT_EQ(p.forward, q.forward);
        EXPECT_EQ(p.bank, q.bank);
        EXPECT_EQ(p.wing_phase, q.wing_phase);
    }
}

TEST(Fauna, OtraSemillaOtroReparto) {
    TerrainData d = jungle_world();
    const Population a(d);
    d.config.seed = 78;
    const Population b(d);
    ASSERT_FALSE(a.flocks.empty());
    ASSERT_FALSE(b.flocks.empty());
    EXPECT_NE(a.flocks.front().center, b.flocks.front().center);
}

TEST(Fauna, VuelaPorEncimaDeSelvaYRio) {
    expect_clear_of_relief(jungle_world());
}

TEST(Fauna, VuelaPorEncimaDeCostaYMar) {
    expect_clear_of_relief(island_world());
}

TEST(Fauna, SinSaltosEntreFotogramas) {
    for (const TerrainData& d : {jungle_world(), island_world()}) {
        const Population world(d);
        for (const Flock& f : world.flocks) {
            const float speed = fauna::traits(f.species).speed_mps;
            // Al principio, a mitad de vuelta y tras horas de partida.
            for (const double t0 : {0.0, 0.98 * tour_s(f), 40000.0}) {
                Pose prev = fauna::pose(f, f.count - 1, t0);
                for (int k = 1; k < 600; ++k) {
                    const Pose p = fauna::pose(f, f.count - 1, t0 + k * kFrameS);
                    ASSERT_LT(glm::distance(p.position, prev.position),
                              2.6f * speed * static_cast<float>(kFrameS))
                        << fauna::traits(f.species).asset << " t0=" << t0;
                    // La mariposa quiebra; un ave no gira más de ~8° por fotograma.
                    ASSERT_GT(glm::dot(p.forward, prev.forward),
                              f.species == Species::Morpho ? 0.95f : 0.99f)
                        << fauna::traits(f.species).asset << " t0=" << t0;
                    ASSERT_LT(std::abs(p.bank - prev.bank), 0.20f)
                        << fauna::traits(f.species).asset << " t0=" << t0;
                    ASSERT_LT(std::abs(p.wing_power - prev.wing_power), 0.15f);
                    prev = p;
                }
            }
        }
    }
}

TEST(Fauna, CadaEspecieEnSuHabitat) {
    const TerrainData selva = jungle_world();
    const Population jungle(selva);
    for (const Species s : {Species::Macaw, Species::Vulture, Species::Heron, Species::Morpho}) {
        EXPECT_GT(jungle.count(s), 0) << fauna::traits(s).asset;
    }
    EXPECT_EQ(jungle.count(Species::Gull), 0);
    EXPECT_EQ(jungle.count(Species::Shearwater), 0);
    for (const Flock& f : jungle.flocks) {
        for (int k = 0; k < 40; ++k) {
            const Pose p = fauna::pose(f, 0, k * 9.0);
            const float height = p.position.y - ground_below(selva, p.position);
            if (f.species == Species::Vulture) {
                EXPECT_GT(height, 80.0f);
                EXPECT_LT(height, 260.0f);
            } else if (f.species == Species::Morpho) {
                const float local_top =
                    jungle.habitat.at_world(p.position.x, p.position.z).floor_m;
                EXPECT_GE(p.position.y, local_top + 1.0f);
                EXPECT_LE(p.position.y, local_top + 4.0f);
            }
        }
    }

    const TerrainData isla = island_world();
    const Population island(isla);
    EXPECT_GT(island.count(Species::Gull), 0);
    EXPECT_GT(island.count(Species::Shearwater), 0);
    EXPECT_EQ(island.count(Species::Macaw), 0);
    EXPECT_EQ(island.count(Species::Morpho), 0);
    for (const Flock& f : island.flocks) {
        const float r = std::hypot(f.center.x, f.center.z);
        if (f.species == Species::Gull) {
            EXPECT_LT(std::abs(r - 1300.0f), 200.0f);
        } else if (f.species == Species::Shearwater) {
            EXPECT_GT(r, 1300.0f);
        }
    }
}

// En el río ancho la garza vuela a ras de agua casi toda la ruta, no sobre
// las copas de la orilla.
TEST(Fauna, GarzasBajasSobreElCauce) {
    const TerrainData d = jungle_world();
    int low = 0;
    int total = 0;
    for (const Flock& f : Population(d).flocks) {
        if (f.species != Species::Heron) {
            continue;
        }
        for (double t = 0.0; t < tour_s(f); t += 1.0) {
            const glm::vec3 p = fauna::pose(f, 0, t).position;
            low += p.y - 95.0f < 15.0f ? 1 : 0;
            ++total;
        }
    }
    ASSERT_GT(total, 0);
    EXPECT_GT(static_cast<double>(low) / total, 0.6);
}

TEST(Fauna, NadaEnMundosSinVidaNiEnElDesierto) {
    for (const TerrainData& d : {jungle_world(WorldKind::Moon), jungle_world(WorldKind::Mars),
                                 blank_world(WorldKind::Dunes, Biome::Desert, 129, 2000.0f)}) {
        const fauna::HabitatGrid habitat(d);
        EXPECT_TRUE(fauna::place_flocks(d, habitat).empty());
        EXPECT_EQ(fauna::Butterflies(d, habitat).habitat_cells(), 0u);
    }
}

TEST(Fauna, RespetaElTopeDeIndividuos) {
    for (const TerrainData& d : {jungle_world(), island_world()}) {
        int total = 0;
        for (const Flock& f : fauna::place_flocks(d, fauna::HabitatGrid(d))) {
            total += f.count;
        }
        EXPECT_LE(total, fauna::kMaxIndividuals);
    }
}

// Contrato con tools/blender/kit_fauna.py: el shader dobla el ala en estas
// cotas y las aves vuelan hacia +X.
TEST(Fauna, ModelosCumplenElContrato) {
    const std::filesystem::path dir = std::filesystem::path(PT_SOURCE_DIR) / "assets/models/fauna";
    for (const fauna::SpeciesTraits& t : fauna::kSpeciesTraits) {
        const auto file = veg::load_glb_file(dir / (std::string(t.asset) + ".glb"));
        ASSERT_TRUE(file.ok()) << file.error;
        ASSERT_EQ(file.meshes.size(), 1u);
        EXPECT_EQ(file.meshes[0].name, t.asset);
        const veg::ModelData& m = file.meshes[0].data;
        EXPECT_GE(m.indices.size() / 3, 40u) << t.asset;
        EXPECT_LE(m.indices.size() / 3, 160u) << t.asset;
        const float half = 0.5f * t.span_m;
        float lo = 0.0f;
        float hi = 0.0f;
        float shoulder_gap = 1.0f;
        float elbow_gap = 1.0f;
        for (const render::Vertex& v : m.vertices) {
            lo = std::min(lo, v.position.z);
            hi = std::max(hi, v.position.z);
            shoulder_gap = std::min(shoulder_gap, std::abs(v.position.z - t.shoulder * half));
            elbow_gap = std::min(elbow_gap, std::abs(v.position.z - t.elbow * half));
        }
        EXPECT_NEAR(hi, half, 0.02f * half) << t.asset;
        EXPECT_NEAR(lo, -half, 0.02f * half) << t.asset;
        EXPECT_LT(shoulder_gap, 0.02f * half) << t.asset;
        EXPECT_LT(elbow_gap, 0.02f * half) << t.asset;
    }
}

TEST(Fauna, ShaderCompilaYEnlaza) {
    ASSERT_TRUE(glslang::InitializeProcess());
    {
        const char* vertex_src = fauna::kFaunaVert;
        const char* fragment_src = fauna::kFaunaFrag;
        glslang::TShader vertex(EShLangVertex);
        glslang::TShader fragment(EShLangFragment);
        vertex.setStrings(&vertex_src, 1);
        fragment.setStrings(&fragment_src, 1);
        const TBuiltInResource* limits = GetDefaultResources();
        EXPECT_TRUE(vertex.parse(limits, 460, ECoreProfile, false, false, EShMsgDefault))
            << vertex.getInfoLog();
        EXPECT_TRUE(fragment.parse(limits, 460, ECoreProfile, false, false, EShMsgDefault))
            << fragment.getInfoLog();
        glslang::TProgram program;
        program.addShader(&vertex);
        program.addShader(&fragment);
        EXPECT_TRUE(program.link(EShMsgDefault)) << program.getInfoLog();
    }
    glslang::FinalizeProcess();
}

// Línea de tomas (--shots) que encuadra una bandada de perfil a `dist_m`.
void print_shot(const TerrainData& d, const Flock& f, int k, double t, float dist_m, float lift_m) {
    const Pose p = fauna::pose(f, 0, t);
    const glm::vec3 side = glm::normalize(glm::vec3{-p.forward.z, 0.0f, p.forward.x});
    const glm::vec3 eye = p.position + side * dist_m + p.forward * (0.4f * dist_m)
                        + glm::vec3{0.0f, lift_m, 0.0f};
    const glm::vec3 to = glm::normalize(p.position - eye);
    const float ground = std::max(d.height.sample(eye.x, eye.z), d.config.sea_level);
    std::cout << "TOMA " << fauna::traits(f.species).asset << '_' << k << ' ' << eye.x << ' '
              << eye.z << ' ' << glm::degrees(std::atan2(to.z, to.x)) << ' '
              << glm::degrees(std::asin(to.y)) << ' ' << eye.y - ground << ' ' << t << '\n';
}

// Diagnóstico con un mundo real: PT_FAUNA_PRESET=<json> PT_FAUNA_CACHE=<bin>.
// Imprime el censo y tomas listas para --shots.
TEST(FaunaDiagnostico, CensoYTomas) {
    const char* preset_path = std::getenv("PT_FAUNA_PRESET");
    const char* cache_path = std::getenv("PT_FAUNA_CACHE");
    if (preset_path == nullptr || cache_path == nullptr) {
        GTEST_SKIP() << "sin PT_FAUNA_PRESET y PT_FAUNA_CACHE";
    }
    const auto preset = terrain::load_preset(preset_path);
    ASSERT_TRUE(preset.has_value());
    const auto data = terrain::load_world_cache(cache_path, preset->config);
    ASSERT_TRUE(data.has_value());
    const fauna::HabitatGrid habitat(*data);
    std::vector<Flock> flocks = fauna::place_flocks(*data, habitat);
    const fauna::Butterflies butterflies(*data, habitat);
    std::cout << "celdas con mariposa: " << butterflies.habitat_cells() << '\n';
    butterflies.gather({0.0f, 0.0f, 0.0f}, 400.0f, flocks);
    constexpr std::array<float, fauna::kSpeciesCount> kDistance{9.0f, 16.0f, 9.0f, 1.1f, 10.0f, 9.0f};
    for (std::size_t s = 0; s < fauna::kSpeciesCount; ++s) {
        int flocks_of = 0;
        int individuals = 0;
        int low = 0;
        for (const Flock& f : flocks) {
            if (f.species != static_cast<Species>(s)) {
                continue;
            }
            const Pose p = fauna::pose(f, 0, 20.0);
            low += p.position.y - ground_below(*data, p.position) < 15.0f ? 1 : 0;
            if (flocks_of < 4) {
                print_shot(*data, f, flocks_of, 20.0, kDistance[s], 0.25f * kDistance[s]);
            }
            ++flocks_of;
            individuals += f.count;
        }
        std::cout << fauna::kSpeciesTraits[s].asset << ": " << flocks_of << " bandadas, "
                  << individuals << " individuos, " << low << " a menos de 15 m\n";
    }
}

} // namespace
