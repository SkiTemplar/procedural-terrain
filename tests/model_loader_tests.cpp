#include "veg/model_loader.h"
#include "veg/species_registry.h"
#include "veg/veg_lod.h"
#include "render/frustum.h"
#include "render/mesh_weld.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

// Comprueba los .glb versionados en assets/models/ contra la especificación del
// kit (rango de altura y presupuesto de triángulos del LOD0) y el lector de GLB.

namespace {

struct SpeciesSpec {
    const char* name;
    float height_min_m;
    float height_max_m;
    std::size_t lod0_budget;
};

// Misma tabla que tools/blender/kit_lib.py (SPECIES).
const SpeciesSpec kKit[] = {
    {"conifer_spruce", 12.0f, 25.0f, 600},   {"conifer_pine", 10.0f, 20.0f, 600},
    {"broadleaf_oak", 10.0f, 18.0f, 600},    {"broadleaf_birch", 8.0f, 15.0f, 600},
    {"juniper", 2.0f, 5.0f, 250},            {"shrub_sage", 0.5f, 1.2f, 250},
    {"cactus_saguaro", 3.0f, 9.0f, 250},     {"palm", 8.0f, 18.0f, 600},
    {"tropical_kapok", 30.0f, 45.0f, 900},   {"tropical_understory", 6.0f, 12.0f, 600},
    {"dead_snag", 4.0f, 10.0f, 600},         {"boulder", 0.5f, 3.0f, 250},
    {"rock_slab", 0.2f, 1.5f, 250},          {"tropical_fern", 0.6f, 1.6f, 250},
    {"tropical_canopy", 20.0f, 32.0f, 600},  {"tropical_ipe", 16.0f, 26.0f, 600},
    {"tropical_liana", 16.0f, 28.0f, 600},
    {"tropical_strangler", 20.0f, 34.0f, 900},
    {"tropical_acai", 10.0f, 18.0f, 600},
    {"tropical_walking_palm", 10.0f, 18.0f, 600},
    {"tropical_treefern", 3.5f, 8.0f, 400},
    {"tropical_heliconia", 2.0f, 4.5f, 300},
    {"tropical_aroid", 0.8f, 2.0f, 250},
    {"tropical_bamboo", 8.0f, 16.0f, 600},
    {"tropical_deadfall", 1.0f, 3.0f, 400},
    {"tropical_waterlily", 0.15f, 0.6f, 300},
    {"atlantic_windpine", 5.0f, 11.0f, 600},
    {"atlantic_beech", 14.0f, 24.0f, 600},
    {"atlantic_willow", 5.0f, 10.0f, 600},
    {"atlantic_hazel", 3.0f, 6.0f, 400},
    {"atlantic_gorse", 0.8f, 2.0f, 250},
    {"atlantic_heather", 0.3f, 0.9f, 200},
    {"atlantic_bracken", 0.6f, 1.5f, 250},
    {"atlantic_marram", 0.5f, 1.2f, 200},
    {"atlantic_reed", 1.2f, 2.6f, 250},
    {"atlantic_driftwood", 0.4f, 1.5f, 250},
    {"atlantic_deadfall", 0.8f, 2.5f, 400},
};

std::filesystem::path models_dir() { return std::filesystem::path(PT_SOURCE_DIR) / "assets" / "models"; }

std::size_t tri_count(const veg::ModelData& m) { return m.indices.size() / 3; }

float height_m(const veg::ModelData& m) {
    float lo = 1e30f, hi = -1e30f;
    for (const auto& v : m.vertices) {
        lo = std::min(lo, v.position.y);
        hi = std::max(hi, v.position.y);
    }
    return hi - lo;
}

float min_y(const veg::ModelData& m) {
    float lo = 1e30f;
    for (const auto& v : m.vertices) lo = std::min(lo, v.position.y);
    return lo;
}

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

TEST(CargadorModelos, NombreYRutaEstables) {
    EXPECT_EQ(veg::model_name("conifer_spruce", 2, 1), "conifer_spruce_v2_lod1");
    EXPECT_EQ(veg::species_model_path("assets/models", "palm"),
              std::filesystem::path("assets/models") / "palm.glb");
}

TEST(CargadorModelos, KitCompletoCargaYCumpleEspecificacion) {
    for (const SpeciesSpec& s : kKit) {
        SCOPED_TRACE(s.name);
        const auto file = veg::load_glb_file(veg::species_model_path(models_dir(), s.name));
        ASSERT_TRUE(file.ok()) << file.error;
        // LOD0 y LOD1 obligatorios; el LOD2 (silueta lejana) es opcional, pero
        // o lo traen todas las variantes o ninguna.
        const std::size_t lods = file.meshes.size() / veg::kModelVariants;
        EXPECT_EQ(file.meshes.size() % veg::kModelVariants, 0u);
        EXPECT_GE(lods, static_cast<std::size_t>(veg::kModelLods));
        EXPECT_LE(lods, static_cast<std::size_t>(veg::kMaxModelLods));
        for (int v = 0; v < veg::kModelVariants; ++v) {
            std::size_t lod0_tris = 0;
            std::size_t prev_tris = 0;
            for (int l = 0; l < static_cast<int>(lods); ++l) {
                const std::string name = veg::model_name(s.name, v, l);
                SCOPED_TRACE(name);
                const auto r = veg::load_species_model(models_dir(), s.name, v, l);
                ASSERT_TRUE(r.ok()) << r.error;
                const std::size_t tris = tri_count(r.model);
                ASSERT_GT(tris, 0u);
                const double ratio = static_cast<double>(tris) / static_cast<double>(std::max<std::size_t>(lod0_tris, 1));
                if (l == 0) {
                    lod0_tris = tris;
                    EXPECT_LE(tris, s.lod0_budget);
                } else if (l == 1) {
                    EXPECT_GE(ratio, 0.25);
                    EXPECT_LE(ratio, 0.45);
                } else {
                    // Silueta mínima: como mucho 64 triángulos (kapok) y
                    // siempre menos que el LOD1. Sin razón fija respecto al
                    // LOD0: las mallas pequeñas (bloque, saguaro) no bajan
                    // del 10 % sin perder la forma.
                    EXPECT_LT(tris, prev_tris);
                    EXPECT_LE(tris, 64u);
                }
                prev_tris = tris;
                const float h = height_m(r.model);
                EXPECT_GE(h, s.height_min_m - 1e-3f);
                EXPECT_LE(h, s.height_max_m + 1e-3f);
                // Origen en la base: el punto más bajo está en y = 0 (la
                // tolerancia cubre el redondeo del exportador).
                EXPECT_NEAR(min_y(r.model), 0.0f, 1e-3f);
            }
        }
    }
}

TEST(CargadorModelos, NormalesUnitariasColorPresenteYOrientacionCoherente) {
    for (const SpeciesSpec& s : kKit) {
        SCOPED_TRACE(s.name);
        const auto file = veg::load_glb_file(veg::species_model_path(models_dir(), s.name));
        ASSERT_TRUE(file.ok()) << file.error;
        for (const auto& m : file.meshes) {
            SCOPED_TRACE(m.name);
            glm::vec3 first = m.data.vertices.front().color;
            bool varied = false;
            for (const auto& v : m.data.vertices) {
                EXPECT_NEAR(glm::length(v.normal), 1.0f, 1e-3f);
                for (int c = 0; c < 3; ++c) {
                    EXPECT_GE(v.color[c], 0.0f);
                    EXPECT_LE(v.color[c], 1.0f);
                }
                varied = varied || glm::any(glm::greaterThan(glm::abs(v.color - first), glm::vec3(1e-3f)));
            }
            EXPECT_TRUE(varied) << "color uniforme: falta el color por vértice";
            // La normal almacenada coincide con la del triángulo según su
            // orientación (sombreado plano): detecta caras invertidas.
            std::size_t inverted = 0;
            for (std::size_t i = 0; i + 2 < m.data.indices.size(); i += 3) {
                const auto& a = m.data.vertices[m.data.indices[i]];
                const auto& b = m.data.vertices[m.data.indices[i + 1]];
                const auto& c = m.data.vertices[m.data.indices[i + 2]];
                const glm::vec3 n = glm::cross(b.position - a.position, c.position - a.position);
                if (glm::dot(n, a.normal) < 0.0f) ++inverted;
            }
            EXPECT_EQ(inverted, 0u);
        }
    }
}

TEST(CargadorModelos, ElColorDeHojaDeLaArtemisaEsElDeSuMalla) {
    const auto dir = veg::find_models_directory(PT_SOURCE_DIR);
    if (!dir) {
        GTEST_SKIP() << "sin assets/models";
    }
    const veg::ModelLoadResult sage = veg::load_species_model(*dir, "shrub_sage", 0, 0);
    ASSERT_TRUE(sage.ok()) << sage.error;
    ASSERT_FALSE(sage.model.vertices.empty());
    glm::vec3 color{0.0f};
    for (const render::Vertex& v : sage.model.vertices) {
        color += v.color;
    }
    color /= static_cast<float>(sage.model.vertices.size());
    EXPECT_NEAR(color.r, veg::kSageFoliage.r, 0.02f);
    EXPECT_NEAR(color.g, veg::kSageFoliage.g, 0.02f);
    EXPECT_NEAR(color.b, veg::kSageFoliage.b, 0.02f);
}

TEST(CargadorModelos, FicheroInexistenteDaErrorExplicito) {
    const auto r = veg::load_species_model(models_dir(), "especie_que_no_existe", 0, 0);
    EXPECT_FALSE(r.ok());
    EXPECT_NE(r.error.find("especie_que_no_existe.glb"), std::string::npos);
}

TEST(CargadorModelos, VarianteOLodFueraDeRangoDaError) {
    EXPECT_FALSE(veg::load_species_model(models_dir(), "palm", veg::kModelVariants, 0).ok());
    EXPECT_FALSE(veg::load_species_model(models_dir(), "palm", 0, -1).ok());
}

TEST(CargadorModelos, GlbCorruptoSeRechazaSinFallar) {
    EXPECT_FALSE(veg::parse_glb({}).ok());
    EXPECT_FALSE(veg::parse_glb(std::vector<std::uint8_t>(64, 0xAB)).ok());

    auto bytes = read_bytes(veg::species_model_path(models_dir(), "boulder"));
    ASSERT_GT(bytes.size(), 100u);
    ASSERT_TRUE(veg::parse_glb(bytes).ok());
    // Truncado a la mitad: el trozo BIN excede el fichero.
    bytes.resize(bytes.size() / 2);
    EXPECT_FALSE(veg::parse_glb(bytes).ok());
}

TEST(CargadorModelos, LecturaEsDeterminista) {
    const auto a = veg::load_species_model(models_dir(), "conifer_spruce", 1, 0);
    const auto b = veg::load_species_model(models_dir(), "conifer_spruce", 1, 0);
    ASSERT_TRUE(a.ok() && b.ok());
    ASSERT_EQ(a.model.vertices.size(), b.model.vertices.size());
    EXPECT_EQ(a.model.indices, b.model.indices);
    for (std::size_t i = 0; i < a.model.vertices.size(); ++i) {
        EXPECT_EQ(a.model.vertices[i].position, b.model.vertices[i].position);
    }
}

TEST(CargadorModelos, JsonValidoConEsquemaIncorrectoDaError) {
    auto bytes = read_bytes(veg::species_model_path(models_dir(), "boulder"));
    ASSERT_GT(bytes.size(), 24u);
    std::uint32_t length = 0;
    std::memcpy(&length, bytes.data() + 12, sizeof(length));
    ASSERT_LE(20u + length, bytes.size());
    std::fill(bytes.begin() + 20, bytes.begin() + 20 + length, ' ');
    bytes[20] = '[';
    bytes[21] = ']';
    EXPECT_NO_THROW(EXPECT_FALSE(veg::parse_glb(bytes).ok()));
}

TEST(CargadorModelos, EncuentraKitDesdeDirectorioAnidado) {
    const auto found = veg::find_models_directory(models_dir() / "subdirectory");
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(found->lexically_normal(), models_dir().lexically_normal());
}

TEST(CargadorModelos, Lod2OpcionalSePideSinRomperYMasAllaEsError) {
    EXPECT_FALSE(veg::load_species_model(models_dir(), "palm", 0, veg::kMaxModelLods).ok());
    for (const SpeciesSpec& s : kKit) {
        SCOPED_TRACE(s.name);
        const auto lod2 = veg::load_species_model(models_dir(), s.name, 0, 2);
        if (!lod2.ok()) {
            // Ausente: error explícito que nombra la malla, nunca una malla a medias.
            EXPECT_NE(lod2.error.find(veg::model_name(s.name, 0, 2)), std::string::npos);
            EXPECT_TRUE(lod2.model.indices.empty());
            continue;
        }
        const auto lod1 = veg::load_species_model(models_dir(), s.name, 0, 1);
        ASSERT_TRUE(lod1.ok()) << lod1.error;
        EXPECT_LT(tri_count(lod2.model), tri_count(lod1.model));
    }
}

TEST(SeleccionLod, DistanciaALaCajaYBandas) {
    const glm::vec3 lo{0.0f, 0.0f, 0.0f};
    const glm::vec3 hi{512.0f, 40.0f, 512.0f};
    // Dentro de la caja: distancia 0 (la celda de la cámara va en LOD0).
    EXPECT_FLOAT_EQ(veg::distance_to_aabb({100.0f, 10.0f, 100.0f}, lo, hi), 0.0f);
    // Fuera por un eje y en diagonal (3D: la altura de la cámara cuenta).
    EXPECT_FLOAT_EQ(veg::distance_to_aabb({-300.0f, 10.0f, 200.0f}, lo, hi), 300.0f);
    EXPECT_FLOAT_EQ(veg::distance_to_aabb({100.0f, 3040.0f, 100.0f}, lo, hi), 3000.0f);
    EXPECT_NEAR(veg::distance_to_aabb({-30.0f, 0.0f, -40.0f}, lo, hi), 50.0f, 1e-4f);

    const veg::LodBands bands{600.0f, 1200.0f};
    EXPECT_EQ(veg::select_lod(0.0f, bands), 0);
    EXPECT_EQ(veg::select_lod(599.0f, bands), 0);
    EXPECT_EQ(veg::select_lod(600.0f, bands), 1);
    EXPECT_EQ(veg::select_lod(1199.0f, bands), 1);
    EXPECT_EQ(veg::select_lod(1200.0f, bands), 2);
    // Monótono: alejarse nunca sube el detalle.
    int prev = 0;
    for (float d = 0.0f; d < 5000.0f; d += 37.0f) {
        const int lod = veg::select_lod(d, bands);
        EXPECT_GE(lod, prev);
        prev = lod;
    }
}

TEST(CargadorModelos, LodsIgualanPlantaYColorDelLod0) {
    for (const char* name : {"tropical_canopy", "tropical_kapok", "tropical_understory"}) {
        std::vector<veg::ModelData> lods;
        for (int l = 0; l < veg::kMaxModelLods; ++l) {
            auto r = veg::load_species_model(models_dir(), name, 0, l);
            if (!r.ok()) break;
            lods.push_back(std::move(r.model));
        }
        ASSERT_GE(lods.size(), 2u);
        const float h1 = height_m(lods[1]);
        veg::match_lod_appearance(lods);
        SCOPED_TRACE(name);
        const veg::TopView base = veg::top_view(lods[0]);
        for (std::size_t l = 1; l < lods.size(); ++l) {
            const veg::TopView tv = veg::top_view(lods[l]);
            EXPECT_NEAR(tv.area / base.area, 1.0f, 0.03f) << "LOD" << l;
            for (int ch = 0; ch < 3; ++ch) {
                EXPECT_NEAR(tv.color[ch], base.color[ch], 0.02f) << "LOD" << l;
            }
        }
        EXPECT_FLOAT_EQ(height_m(lods[1]), h1); // la altura no cambia
    }
}

TEST(SoldaduraMallas, MismaImagenConMenosVerticesEnTodoElKit) {
    for (const SpeciesSpec& s : kKit) {
        for (int l = 0; l < veg::kModelLods; ++l) {
            const auto r = veg::load_species_model(models_dir(), s.name, 0, l);
            ASSERT_TRUE(r.ok()) << r.error;
            const auto& src = r.model;
            const render::WeldedMesh w = render::weld_mesh(src.vertices, src.indices);
            SCOPED_TRACE(veg::model_name(s.name, 0, l));
            ASSERT_EQ(w.indices.size(), src.indices.size());
            ASSERT_EQ(w.shadow_indices.size(), src.indices.size());
            for (std::size_t t = 0; t < src.indices.size(); t += 3) {
                // Rotación del triángulo original: mismo sentido de giro.
                const glm::vec3 a = src.vertices[src.indices[t]].position;
                const glm::vec3 b = src.vertices[src.indices[t + 1]].position;
                const glm::vec3 c = src.vertices[src.indices[t + 2]].position;
                const glm::vec3 p0 = w.vertices[w.indices[t]].position;
                const glm::vec3 p1 = w.vertices[w.indices[t + 1]].position;
                const glm::vec3 p2 = w.vertices[w.indices[t + 2]].position;
                const bool rotated = (p0 == a && p1 == b && p2 == c) || (p0 == b && p1 == c && p2 == a)
                                  || (p0 == c && p1 == a && p2 == b);
                ASSERT_TRUE(rotated) << "triángulo " << t / 3;
                // El vértice provocador (último) lleva el color que pintaba la cara.
                EXPECT_EQ(w.vertices[w.indices[t + 2]].color, src.vertices[src.indices[t + 2]].color);
                for (int k = 0; k < 3; ++k) {
                    EXPECT_EQ(w.vertices[w.shadow_indices[t + k]].position,
                              w.vertices[w.indices[t + k]].position);
                }
            }
            EXPECT_LE(w.vertices.size() * 10, src.vertices.size() * 6);
        }
    }
}

TEST(SeleccionLod, BarridoDeSombraVaEnSentidoContrarioAlSol) {
    // Sol a 45° hacia +x: la sombra cae hacia -x y baja hasta el suelo (y = 40).
    const glm::vec3 sun = glm::normalize(glm::vec3{1.0f, 1.0f, 0.0f});
    glm::vec3 lo{0.0f, 100.0f, 0.0f};
    glm::vec3 hi{10.0f, 140.0f, 10.0f};
    render::sweep_shadow(lo, hi, sun, 40.0f);
    // Recorrido vertical 140 - 40 = 100 m: a 45° también 100 m en horizontal.
    EXPECT_NEAR(lo.x, -100.0f, 1e-3f);
    EXPECT_NEAR(lo.y, 0.0f, 1e-3f);
    EXPECT_NEAR(hi.x, 10.0f, 1e-3f);
    EXPECT_NEAR(hi.y, 140.0f, 1e-3f);
    EXPECT_NEAR(lo.z, 0.0f, 1e-3f);
    EXPECT_NEAR(hi.z, 10.0f, 1e-3f);
    // Sol rasante: el barrido queda acotado (pendiente mínima 0.05).
    glm::vec3 lo2{0.0f, 0.0f, 0.0f};
    glm::vec3 hi2{1.0f, 10.0f, 1.0f};
    render::sweep_shadow(lo2, hi2, glm::vec3{1.0f, 0.0f, 0.0f}, 0.0f);
    EXPECT_NEAR(lo2.x, -200.0f, 1e-3f);
}

TEST(SeleccionLod, FrustumConReceptoresDescartaLoQueNoSombreaNadaVisible) {
    // Volumen del sol enorme (lo corta todo) y receptores: un cubo de 100 m
    // alrededor del origen. Sol cenital: la sombra cae en vertical.
    const render::Frustum light(glm::ortho(-1e4f, 1e4f, -1e4f, 1e4f, -1e4f, 1e4f));
    const render::Frustum slice(glm::ortho(-50.0f, 50.0f, -50.0f, 50.0f, -50.0f, 50.0f));
    const render::Frustum casters =
        light.with_shadow_receivers(slice, glm::vec3{0.0f, 1.0f, 0.0f}, -1000.0f);
    // Encima de los receptores (su sombra baja hasta ellos): hace falta.
    EXPECT_TRUE(casters.intersects({-5.0f, 200.0f, -5.0f}, {5.0f, 220.0f, 5.0f}));
    // Al lado, fuera de la columna: no sombrea nada visible.
    EXPECT_FALSE(casters.intersects({300.0f, 200.0f, 300.0f}, {310.0f, 220.0f, 310.0f}));
    // Sin receptores, el volumen del sol lo acepta.
    EXPECT_TRUE(light.intersects({300.0f, 200.0f, 300.0f}, {310.0f, 220.0f, 310.0f}));
}

TEST(SeleccionLod, TeselasMortonCubrenLaCeldaSinRepetir) {
    std::vector<int> seen(veg::kTilesPerCell, 0);
    for (int tz = 0; tz < veg::kTileSide; ++tz) {
        for (int tx = 0; tx < veg::kTileSide; ++tx) {
            const int m = veg::tile_morton(tx, tz);
            ASSERT_GE(m, 0);
            ASSERT_LT(m, veg::kTilesPerCell);
            ++seen[static_cast<std::size_t>(m)];
        }
    }
    for (int c : seen) EXPECT_EQ(c, 1);
    // Un bloque 2x2 alineado es contiguo en orden Morton.
    EXPECT_EQ(veg::tile_morton(2, 4), 32 + 4);
    EXPECT_EQ(veg::tile_morton(3, 5), 32 + 4 + 3);
}

TEST(SeleccionLod, TramosNoCruzanBloquesAunqueSuPrimeraTeselaEsteVacia) {
    // 2 instancias por tesela; vacías la 4 y la 8, primeras de su bloque de 4.
    std::vector<unsigned> start(veg::kTilesPerCell + 1, 0);
    for (int t = 0; t < veg::kTilesPerCell; ++t) {
        const bool empty = t == 4 || t == 8;
        start[static_cast<std::size_t>(t) + 1] = start[static_cast<std::size_t>(t)] + (empty ? 0u : 2u);
    }
    const std::vector<int> lod(veg::kTilesPerCell, 0);
    std::vector<std::pair<int, int>> tiles;
    unsigned instances = 0;
    veg::for_each_tile_run(
        lod.data(), start.data(),
        [&](int, unsigned, unsigned c, int t0, int t1) {
            tiles.emplace_back(t0, t1);
            instances += c;
        },
        4);
    ASSERT_EQ(tiles.size(), 16u);
    EXPECT_EQ(tiles[0], std::make_pair(0, 4));
    EXPECT_EQ(tiles[1], std::make_pair(5, 8));
    EXPECT_EQ(tiles[2], std::make_pair(9, 12));
    for (const auto& [t0, t1] : tiles) {
        EXPECT_EQ(t0 / 4, (t1 - 1) / 4);
    }
    EXPECT_EQ(instances, start[veg::kTilesPerCell]);
}

TEST(SeleccionLod, TramosUnenTeselasDelMismoLodYSaltanLasRecortadas) {
    // 64 teselas con 2 instancias cada una, salvo la 5 (vacía).
    std::vector<unsigned> start(veg::kTilesPerCell + 1, 0);
    for (int t = 0; t < veg::kTilesPerCell; ++t) {
        start[static_cast<std::size_t>(t) + 1] = start[static_cast<std::size_t>(t)] + (t == 5 ? 0u : 2u);
    }
    std::vector<int> lod(veg::kTilesPerCell, 1);
    lod[0] = 0;
    lod[1] = 0;
    lod[3] = veg::kTileCulled;
    lod[5] = 0; // vacía: no corta el tramo de LOD1 entre la 4 y la 6
    for (int t = 40; t < veg::kTilesPerCell; ++t) lod[static_cast<std::size_t>(t)] = 2;

    struct Run { int lod; unsigned first; unsigned count; };
    std::vector<Run> runs;
    std::vector<std::pair<int, int>> tiles;
    veg::for_each_tile_run(lod.data(), start.data(), [&](int l, unsigned f, unsigned c, int t0, int t1) {
        runs.push_back({l, f, c});
        tiles.emplace_back(t0, t1);
    });
    ASSERT_EQ(runs.size(), 4u);
    EXPECT_EQ(runs[0].lod, 0); EXPECT_EQ(runs[0].first, 0u); EXPECT_EQ(runs[0].count, 4u);
    EXPECT_EQ(runs[1].lod, 1); EXPECT_EQ(runs[1].first, 4u); EXPECT_EQ(runs[1].count, 2u);
    EXPECT_EQ(runs[2].lod, 1); EXPECT_EQ(runs[2].first, 8u);
    EXPECT_EQ(runs[2].count, start[40] - 8u);
    EXPECT_EQ(runs[3].lod, 2); EXPECT_EQ(runs[3].first, start[40]);
    EXPECT_EQ(runs[3].first + runs[3].count, start[veg::kTilesPerCell]);
    // Teselas de cada tramo (la vacía 5 queda dentro del tramo de la 4 a la 39).
    EXPECT_EQ(tiles[0], std::make_pair(0, 2));
    EXPECT_EQ(tiles[1], std::make_pair(2, 3));
    EXPECT_EQ(tiles[2], std::make_pair(4, 40));
    EXPECT_EQ(tiles[3], std::make_pair(40, 64));
    // Todo recortado: ningún tramo.
    std::vector<int> none(veg::kTilesPerCell, veg::kTileCulled);
    int n = 0;
    veg::for_each_tile_run(none.data(), start.data(), [&](int, unsigned, unsigned, int, int) { ++n; });
    EXPECT_EQ(n, 0);
}
