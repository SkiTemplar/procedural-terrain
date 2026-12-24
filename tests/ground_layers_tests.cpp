// Contacto entre materiales: la malla lleva coberturas continuas y el color de
// lo que hay debajo; el borde lo dibuja el fragment. Si el contacto volviera al
// color del nodo, reaparecerían los dientes de sierra con la forma de los
// triángulos.

#include "terrain/palette.h"
#include "terrain/strata.h"
#include "veg/snow_mask.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {

using terrain::Material;

constexpr int kRes = 65;
constexpr float kSizeM = 256.0f; // celdas de 4 m
constexpr float kFacetM = 4.0f;

// Llano a `height_m` con `left` en x < 0 y `right` en x >= 0.
terrain::TerrainData two_materials(terrain::WorldKind world, float height_m, Material left,
                                   Material right) {
    terrain::TerrainData data;
    data.config.world = world;
    data.config.size_m = kSizeM;
    data.config.sea_level = 0.0f;
    data.snow_line_m = 1000.0f;
    data.max_height_m = 1600.0f;
    data.height = terrain::Heightfield(kRes, kSizeM);
    const std::size_t n = static_cast<std::size_t>(kRes) * kRes;
    data.hydrology.water_level.assign(n, std::numeric_limits<float>::quiet_NaN());
    data.material.resize(n);
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            data.height.at(x, z) = height_m;
            data.material[static_cast<std::size_t>(z) * kRes + static_cast<std::size_t>(x)] =
                data.height.world_x(x) < 0.0f ? left : right;
        }
    }
    return data;
}

// Capas a lo largo de x, cruzando el contacto, cada cuarto de celda.
std::vector<terrain::Palette::Layers> across(const terrain::TerrainData& data) {
    const terrain::Palette palette(data);
    std::vector<terrain::Palette::Layers> out;
    for (float x = -40.0f; x <= 40.0f; x += 1.0f) {
        const int cx = std::clamp(static_cast<int>(std::lround((x + 0.5f * kSizeM) / 4.0f)), 0,
                                  kRes - 1);
        const Material m = data.material[static_cast<std::size_t>(kRes / 2) * kRes
                                         + static_cast<std::size_t>(cx)];
        const glm::vec3 p{x, data.height.at(cx, kRes / 2), 0.0f};
        out.push_back(palette.layers(m, 0.0f, 0.3f, {0.0f, 1.0f, 0.0f}, p, x, 0.0f, 7u, kFacetM));
    }
    return out;
}

template <typename Field>
float largest_step(const std::vector<terrain::Palette::Layers>& line, Field field) {
    float step = 0.0f;
    for (std::size_t i = 1; i < line.size(); ++i) {
        step = std::max(step, std::abs(field(line[i]) - field(line[i - 1])));
    }
    return step;
}

} // namespace

TEST(CapasDelSuelo, LaArenaDelErgLlegaComoCoberturaContinua) {
    const auto data =
        two_materials(terrain::WorldKind::Dunes, 100.0f, Material::Sand, Material::Gravel);
    const auto line = across(data);
    EXPECT_FLOAT_EQ(line.front().sand, 1.0f);
    EXPECT_FLOAT_EQ(line.back().sand, 0.0f);
    EXPECT_LT(largest_step(line, [](const auto& l) { return l.sand; }), 0.15f);
    // El color del nodo es el del reg a los dos lados: el contacto no está en él.
    EXPECT_LT(largest_step(line, [](const auto& l) { return l.base.r; }), 0.03f);
}

TEST(CapasDelSuelo, LaNieveNoSaltaEntreSuCeldaYLaRoca) {
    const auto data =
        two_materials(terrain::WorldKind::Fjord, 700.0f, Material::Snow, Material::Rock);
    const auto line = across(data);
    EXPECT_GT(line.front().snow, 0.9f);
    EXPECT_LT(line.back().snow, 0.5f);
    EXPECT_LT(largest_step(line, [](const auto& l) { return l.snow; }), 0.15f);
    // Debajo de la nieve hay roca, no blanco.
    EXPECT_LT(std::max({line.front().base.r, line.front().base.g, line.front().base.b}), 0.6f);
}

TEST(CapasDelSuelo, SinEstratosNiArenaPropiaNoHayEsasCapas) {
    const auto data =
        two_materials(terrain::WorldKind::Fjord, 50.0f, Material::Sand, Material::Rock);
    for (const auto& l : across(data)) {
        EXPECT_EQ(l.sand, 0.0f);
        EXPECT_EQ(l.strata, 0.0f);
    }
}

TEST(CapasDelSuelo, ElColorPorProfundidadEsElDeLaCapaQueAflora) {
    terrain::Stratigraphy strata;
    strata.layers = {{100.0f, 0.5f, 1.0f, {0.8f, 0.4f, 0.2f}},
                     {100.0f, 0.5f, 1.0f, {0.3f, 0.3f, 0.3f}}};
    strata.res = 2;
    strata.top_m.assign(4, 500.0f);
    EXPECT_FLOAT_EQ(terrain::strata_color_at_depth(strata, 50.0f).r, 0.8f);
    EXPECT_FLOAT_EQ(terrain::strata_color_at_depth(strata, 150.0f).r, 0.3f);
    // La tabla que lee el shader y el color por cota salen de la misma función.
    EXPECT_EQ(terrain::strata_color(strata, 450.0f, 0.0f, 0.0f, kSizeM),
              terrain::strata_color_at_depth(strata, 50.0f));
}

// La nieve que ve la siembra es la que se pinta: si las dos reglas se separan,
// vuelve a crecer césped sobre un nevero.
TEST(NieveYVegetacion, LaConsultaDaLaMismaNieveQueSePinta) {
    for (const float height : {300.0f, 700.0f, 760.0f, 820.0f, 1100.0f}) {
        const auto data =
            two_materials(terrain::WorldKind::MountainRange, height, Material::Snow, Material::Grass);
        const terrain::Palette palette(data);
        const auto line = across(data);
        const terrain::DetailSampler sampler(data);
        for (std::size_t i = 0; i < line.size(); ++i) {
            const float x = -40.0f + static_cast<float>(i);
            const Material m = sampler.material_near(x, 0.0f);
            EXPECT_EQ(line[i].snow,
                      palette.snow_on(m, {0.0f, 1.0f, 0.0f}, height, x, 0.0f, kFacetM));
        }
    }
}

TEST(NieveYVegetacion, LaPraderaNevadaNoLlevaHierbaYLaVerdeNoCambia) {
    const auto share_at = [](float height) {
        const auto data =
            two_materials(terrain::WorldKind::MountainRange, height, Material::Grass, Material::Grass);
        const terrain::DetailSampler sampler(data);
        return veg::herb_snow_share(veg::SnowMask(data, sampler).at(3.0f, 5.0f));
    };
    EXPECT_EQ(share_at(1300.0f), 0.0f);
    EXPECT_EQ(share_at(200.0f), 1.0f);
}

TEST(NieveYVegetacion, SoloLaConiferaAdultaAsomaJuntoAlContacto) {
    constexpr float kContact = 0.5f;
    EXPECT_EQ(veg::herb_snow_share(kContact), 0.0f);
    EXPECT_EQ(veg::tree_snow_share(kContact, false, 0.9f), 0.0f);
    EXPECT_EQ(veg::tree_snow_share(kContact, true, 0.1f), 0.0f);
    EXPECT_GT(veg::tree_snow_share(kContact, true, 0.9f), 0.3f);
    EXPECT_EQ(veg::tree_snow_share(0.9f, true, 0.9f), 0.0f);
}

TEST(HierbaSeca, ElDesiertoDaPajaYLosBiomasHumedosNoCambian) {
    using terrain::Biome;
    for (const Biome b : {Biome::TemperateForest, Biome::Boreal, Biome::Tundra, Biome::Rainforest,
                          Biome::Wetland}) {
        EXPECT_EQ(terrain::dry_herb(terrain::ground_look(b), 0.9f).weight, 0.0f);
    }
    for (const Biome b : {Biome::Desert, Biome::Steppe, Biome::Woodland}) {
        const terrain::DryHerb dry = terrain::dry_herb(terrain::ground_look(b), 0.6f);
        const glm::vec3 blade = dry.tint * terrain::kAtlanticGrass;
        EXPECT_GT(dry.weight, 0.95f);
        EXPECT_GT(blade.r, blade.g); // paja: el rojo pasa al verde
        EXPECT_GT(blade.g, blade.b);
    }
}

// Un torrente de pared no guarda limo: su lecho lleva el color de la roca de
// al lado. El de un río tendido sigue siendo de grava y limo.
TEST(LechoDeGarganta, LaParedMojadaEsRocaYElCauceTendidoNo) {
    const auto base_of = [](Material m, float tan_slope) {
        auto data = two_materials(terrain::WorldKind::Fjord, 0.0f, m, m);
        for (int z = 0; z < kRes; ++z) {
            for (int x = 0; x < kRes; ++x) {
                data.height.at(x, z) = 200.0f + tan_slope * data.height.world_x(x);
            }
        }
        const terrain::Palette palette(data);
        const glm::vec3 n = glm::normalize(glm::vec3{-tan_slope, 1.0f, 0.0f});
        return palette.layers(m, 0.0f, 0.3f, n, {0.0f, 200.0f, 0.0f}, 0.0f, 0.0f, 7u, kFacetM)
            .base;
    };
    const auto green = [](const glm::vec3& c) { return c.g - 0.5f * (c.r + c.b); };
    for (const Material bed : {Material::LakeBed, Material::RiverBed}) {
        // Queda el salto de valor entre caras, que es mayor en la roca.
        EXPECT_LT(glm::length(base_of(bed, 2.5f) - base_of(Material::Rock, 2.5f)), 0.03f);
        EXPECT_GT(glm::length(base_of(bed, 0.1f) - base_of(Material::Rock, 0.1f)), 0.05f);
    }
    EXPECT_LT(green(base_of(Material::LakeBed, 2.5f)), 0.02f);
}

// El calado se mide en el nodo y no donde el serpenteo lee el material: en una
// pared, 4 m de desvío ponían la lámina 10 m por encima de la roca emergida.
TEST(LechoDeGarganta, ElSerpenteoNoOscureceLaRocaEmergida) {
    constexpr float kTan = 2.5f;
    const auto base_at = [](bool wet) {
        auto data = two_materials(terrain::WorldKind::Fjord, 0.0f, Material::RiverBed,
                                  Material::RiverBed);
        for (int z = 0; z < kRes; ++z) {
            for (int x = 0; x < kRes; ++x) {
                const float y = 200.0f + kTan * data.height.world_x(x);
                data.height.at(x, z) = y;
                if (wet) {
                    data.hydrology.water_level[static_cast<std::size_t>(z) * kRes
                                               + static_cast<std::size_t>(x)] = y;
                }
            }
        }
        const terrain::Palette palette(data);
        const glm::vec3 n = glm::normalize(glm::vec3{-kTan, 1.0f, 0.0f});
        return palette.layers(Material::RiverBed, 0.0f, 0.3f, n, {0.0f, 200.0f, 0.0f}, 4.0f,
                              0.0f, 7u, kFacetM)
            .base;
    };
    EXPECT_LT(glm::length(base_at(true) - base_at(false)), 0.01f);
}

// El descarte por teselas es solo una optimización: en una ladera que cruza la
// línea de nieve da lo mismo que preguntar a la paleta en cada punto.
TEST(NieveYVegetacion, ElDescartePorTeselasNoPierdeNieve) {
    constexpr int kWide = 513; // 16 teselas de lado
    constexpr float kWideM = 2048.0f;
    terrain::TerrainData data;
    data.config.world = terrain::WorldKind::MountainRange;
    data.config.size_m = kWideM;
    data.config.sea_level = 0.0f;
    data.snow_line_m = 1000.0f;
    data.max_height_m = 1600.0f;
    data.height = terrain::Heightfield(kWide, kWideM);
    data.material.assign(static_cast<std::size_t>(kWide) * kWide, Material::Grass);
    for (int z = 0; z < kWide; ++z) {
        for (int x = 0; x < kWide; ++x) {
            data.height.at(x, z) = 750.0f + 0.7f * data.height.world_x(x);
        }
    }
    // Un nevero aislado de la ecología, muy por debajo del resto.
    data.material[static_cast<std::size_t>(kWide / 2) * kWide + 40] = Material::Snow;
    const terrain::DetailSampler sampler(data);
    const veg::SnowMask mask(data, sampler);
    int snowy = 0;
    int bare = 0;
    for (float z = -60.0f; z <= 60.0f; z += 5.0f) {
        for (float x = -1000.0f; x <= 1000.0f; x += 5.0f) {
            const float snow = mask.at(x, z);
            EXPECT_EQ(snow, mask.painted(x, z)) << x << ", " << z;
            (snow > 0.0f ? snowy : bare) += 1;
        }
    }
    EXPECT_GT(snowy, 1000);
    EXPECT_GT(bare, 1000);
}

TEST(CapasDelSuelo, LosBancosVarianDentroDeSuCapa) {
    terrain::Stratigraphy strata;
    strata.layers = {{100.0f, 0.9f, 0.7f, {0.5f, 0.4f, 0.3f}, 4.0f, 0.15f},
                     {100.0f, 0.0f, 4.0f, {0.6f, 0.4f, 0.3f}}};
    // Entre los contactos de la capa el color solo se aparta lo que dice su
    // contraste, y cambia de un banco a otro sin saltos entre muestras.
    float lo = 10.0f;
    float hi = 0.0f;
    float previous = terrain::strata_color_at_depth(strata, 10.0f).g;
    for (float d = 10.0f; d < 90.0f; d += 0.05f) {
        const float g = terrain::strata_color_at_depth(strata, d).g;
        EXPECT_LE(std::abs(g / 0.4f - 1.0f), 0.15f + 1e-4f) << "a " << d << " m";
        EXPECT_LT(std::abs(g - previous), 0.03f) << "a " << d << " m";
        previous = g;
        lo = std::min(lo, g);
        hi = std::max(hi, g);
    }
    EXPECT_GT(hi - lo, 0.04f) << "la capa sale lisa";
    // La capa masiva no declara bancos y es la que lleva barniz.
    EXPECT_FLOAT_EQ(terrain::strata_color_at_depth(strata, 150.0f).g, 0.4f);
    EXPECT_EQ(terrain::strata_massive_at_depth(strata, 50.0f), 0.0f);
    EXPECT_EQ(terrain::strata_massive_at_depth(strata, 150.0f), 1.0f);
}
