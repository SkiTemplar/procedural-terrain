#include "veg/model_loader.h"

#include <glm/glm.hpp>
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
        EXPECT_EQ(file.meshes.size(), static_cast<std::size_t>(veg::kModelVariants * veg::kModelLods));
        for (int v = 0; v < veg::kModelVariants; ++v) {
            std::size_t lod0_tris = 0;
            for (int l = 0; l < veg::kModelLods; ++l) {
                const std::string name = veg::model_name(s.name, v, l);
                SCOPED_TRACE(name);
                const auto r = veg::load_species_model(models_dir(), s.name, v, l);
                ASSERT_TRUE(r.ok()) << r.error;
                const std::size_t tris = tri_count(r.model);
                ASSERT_GT(tris, 0u);
                if (l == 0) {
                    lod0_tris = tris;
                    EXPECT_LE(tris, s.lod0_budget);
                } else {
                    const double ratio = static_cast<double>(tris) / static_cast<double>(lod0_tris);
                    EXPECT_GE(ratio, 0.25);
                    EXPECT_LE(ratio, 0.45);
                }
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
