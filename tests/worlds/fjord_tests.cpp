// Contrato del mundo «fiordos»: costa glaciar con artesas en U inundadas por el mar.

#include "terrain/generator.h"
#include "terrain/glacial.h"
#include "terrain/coast.h"
#include "terrain/preset.h"
#include "terrain/world_recipe.h"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#ifndef PT_PRESET_DIR
#error "fjord_tests necesita PT_PRESET_DIR (CMakeLists.txt)"
#endif

namespace {

terrain::TerrainConfig fjord_config(int resolution) {
    const auto preset = terrain::load_preset(std::string(PT_PRESET_DIR) + "/fiordos.json");
    terrain::TerrainConfig cfg = preset ? preset->config : terrain::TerrainConfig{};
    cfg.resolution = resolution;
    const float area_k = static_cast<float>(resolution) / 4096.0f;
    cfg.erosion_droplets = static_cast<int>(400000.0f * area_k * area_k);
    return cfg;
}

} // namespace

TEST(MundoFjord, RecetaDeCostaGlaciarConOceano) {
    const auto r = terrain::recipe_for(terrain::WorldKind::Fjord);
    EXPECT_TRUE(r.has_ocean);
    // Recorte de costa: la tierra sigue más allá de la ventana.
    EXPECT_GT(r.sim_margin, 0.0f);
    EXPECT_FALSE(r.crag_terraces);
    EXPECT_EQ(terrain::parse_world_kind("fiordos"), terrain::WorldKind::Fjord);
}

TEST(MotorGlaciar, TalladoEnUSobreValleEnVConSobreexcavacionAcotada) {
    // Valle en V sintético con pendiente hacia z = res - 1: el hielo nace en la
    // cabecera alta (z = 0) y baja por el eje x = res / 2.
    constexpr int kRes = 65;
    constexpr float kCell = 60.0f;
    std::vector<float> bed(static_cast<std::size_t>(kRes) * kRes);
    for (int z = 0; z < kRes; ++z) {
        const float axial = 1100.0f * (1.0f - static_cast<float>(z) / static_cast<float>(kRes - 1));
        for (int x = 0; x < kRes; ++x) {
            const float dx = std::abs(static_cast<float>(x - kRes / 2)) * kCell;
            bed[static_cast<std::size_t>(z) * kRes + x] = axial + 0.55f * dx;
        }
    }
    terrain::GlacialParams p;
    p.sea_bed_m = 0.0f;
    p.ela_m = {650.0f, 450.0f};
    p.years_per_cycle = 12000.0f;
    p.erosion_k = 1.5e-4f;
    p.overdeepening_ratio = 0.5f;

    const auto a = terrain::glaciate(bed, kRes, kCell, p);
    const auto b = terrain::glaciate(bed, kRes, kCell, p);
    EXPECT_EQ(a.bed, b.bed); // determinismo exacto
    EXPECT_GT(a.stats.max_ice_m, 40.0f);
    EXPECT_GT(a.stats.max_erosion_m, 15.0f);
    EXPECT_GT(a.stats.glaciated_fraction, 0.1f);
    for (float h : a.bed) {
        EXPECT_TRUE(std::isfinite(h));
    }
    // En un corte medio del valle, los flancos inmediatos se rebajan junto al
    // eje (ensanchamiento en artesa) y el eje baja respecto al V original.
    const int zm = kRes / 2;
    const int xc = kRes / 2;
    const auto at = [&](const std::vector<float>& v, int x) {
        return v[static_cast<std::size_t>(zm) * kRes + x];
    };
    EXPECT_LT(at(a.bed, xc), at(bed, xc) - 5.0f);
    EXPECT_LT(at(a.bed, xc - 2) + at(a.bed, xc + 2), at(bed, xc - 2) + at(bed, xc + 2) - 10.0f);
}

TEST(MotorGlaciar, InlandsisTallaArtesaBajoElMarConUmbralYConservaLaMeseta) {
    // Meseta a 900 m con un valle en V que baja hacia el mar (z creciente):
    // fondo a 40 m en la costa y +3 % tierra adentro. Más allá, mar de 200 m.
    constexpr int kRes = 97;
    constexpr float kCell = 80.0f;
    constexpr int kCoastZ = 80;
    std::vector<float> bed(static_cast<std::size_t>(kRes) * kRes);
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            float h = -200.0f;
            if (z < kCoastZ) {
                const float floor_m = 40.0f + 0.03f * static_cast<float>(kCoastZ - z) * kCell;
                const float dx = std::abs(static_cast<float>(x - kRes / 2)) * kCell;
                h = std::min(900.0f, floor_m + 0.7f * dx);
            }
            bed[static_cast<std::size_t>(z) * kRes + x] = h;
        }
    }
    terrain::GlacialParams p;
    p.sea_bed_m = 0.0f;
    p.ela_m = {700.0f, 500.0f};
    p.years_per_cycle = 20000.0f;
    p.erosion_k = 1.6e-4f;
    p.calving_depth_m = 60.0f;
    p.cold_base_thickness_m = 120.0f;
    p.warm_base_thickness_m = 420.0f;
    p.inflow_m2_yr = 2.0e3f;
    p.inflow_dir_x = 0.0f;
    p.inflow_dir_z = 1.0f;

    const auto a = terrain::glaciate(bed, kRes, kCell, p);
    const auto b = terrain::glaciate(bed, kRes, kCell, p);
    EXPECT_EQ(a.bed, b.bed);
    const auto at = [&](const std::vector<float>& v, int x, int z) {
        return v[static_cast<std::size_t>(z) * kRes + x];
    };
    const int xc = kRes / 2;
    // El eje del valle queda bajo el nivel del mar tierra adentro: fiordo.
    float deepest = 0.0f;
    int deepest_z = 0;
    for (int z = 1; z < kCoastZ; ++z) {
        if (at(a.bed, xc, z) < deepest) {
            deepest = at(a.bed, xc, z);
            deepest_z = z;
        }
    }
    EXPECT_LT(deepest, -60.0f);
    // Umbral: la boca queda más somera que el interior de la artesa.
    EXPECT_LT(deepest_z, kCoastZ - 4);
    EXPECT_GT(at(a.bed, xc, kCoastZ - 1), deepest + 30.0f);
    // Artesa: el rebaje alcanza los flancos (a 240 m del eje baja al menos
    // un tercio que el eje) y ninguna pared queda más empinada que la rotura
    // de la roca.
    const float axis_cut = at(bed, xc, deepest_z) - at(a.bed, xc, deepest_z);
    const float flank_cut = at(bed, xc + 3, deepest_z) - at(a.bed, xc + 3, deepest_z);
    EXPECT_GT(flank_cut, 0.33f * axis_cut);
    for (int x = 1; x < kRes; ++x) {
        EXPECT_LT(std::abs(at(a.bed, x, deepest_z) - at(a.bed, x - 1, deepest_z)) / kCell, 1.5f);
    }
    // Base fría: la meseta lejos del valle apenas se toca.
    EXPECT_LT(at(bed, 6, 40) - at(a.bed, 6, 40), 25.0f);
    EXPECT_LT(at(bed, kRes - 7, 40) - at(a.bed, kRes - 7, 40), 25.0f);
}

TEST(MundoFjord, GeneraCostaGlaciarDeterministaConFiordosProfundosYCumbres) {
    const auto cfg = fjord_config(256);
    const auto a = terrain::generate(cfg);
    const auto b = terrain::generate(cfg);
    EXPECT_EQ(terrain::heightfield_hash(a.height), terrain::heightfield_hash(b.height));
    EXPECT_EQ(a.material, b.material);

    const auto [lo, hi] = std::minmax_element(a.height.data().begin(), a.height.data().end());
    EXPECT_LT(*lo, cfg.sea_level - 40.0f);  // mar y canales profundos
    EXPECT_GT(*hi, cfg.sea_level + 500.0f); // paredes y cumbres glaciares

    const auto count = [&](terrain::Material m) {
        return std::count(a.material.begin(), a.material.end(), m);
    };
    EXPECT_GT(count(terrain::Material::Seabed), 0);
    EXPECT_GT(count(terrain::Material::Rock), 0);
    EXPECT_GT(count(terrain::Material::Snow), 0);
}

TEST(MundoFjord, ElMarAbiertoQuedaAUnLadoYElFiordoAcabaEnCabecera) {
    const auto cfg = fjord_config(256);
    const auto data = terrain::generate(cfg);
    const glm::vec3 plane = terrain::open_sea_halfplane(data.height, cfg.sea_level);
    const glm::vec2 n{plane.x, plane.y};
    ASSERT_NEAR(glm::length(n), 1.0f, 1.0e-3f);

    // El semiplano separa el contorno: tierra por debajo del corte, mar por
    // encima. El borde de tierra adentro (el opuesto al mar) no lo cruza el
    // fiordo: acaba antes, en su cabecera.
    const terrain::Heightfield& hf = data.height;
    const int res = hf.resolution();
    int border = 0;
    int agree = 0;
    int inland = 0;
    int inland_sea = 0;
    const float inland_cut = -0.45f * hf.size();
    const auto visit = [&](int x, int z) {
        const float s = hf.world_x(x) * n.x + hf.world_z(z) * n.y;
        const bool is_sea = hf.at(x, z) <= cfg.sea_level;
        ++border;
        agree += is_sea == (s > plane.z) ? 1 : 0;
        if (s < inland_cut) {
            ++inland;
            inland_sea += is_sea ? 1 : 0;
        }
    };
    for (int k = 0; k < res; ++k) {
        visit(k, 0);
        visit(k, res - 1);
        visit(0, k);
        visit(res - 1, k);
    }
    EXPECT_GT(agree, border * 9 / 10);
    ASSERT_GT(inland, 0);
    EXPECT_EQ(inland_sea, 0);

    // Suelo postglaciar: la superficie que cubrió el hielo tiene edad.
    ASSERT_FALSE(data.surface_age_yr.empty());
    EXPECT_LT(*std::min_element(data.surface_age_yr.begin(), data.surface_age_yr.end()), 2.0e4f);
    EXPECT_GT(std::count(data.material.begin(), data.material.end(), terrain::Material::Forest), 0);
}

TEST(SemiplanoDeMarAbierto, ApuntaAlMarYNoExisteSinCosta) {
    // Tierra en las filas z < 20 y mar en el resto: el mar queda hacia +z.
    terrain::Heightfield hf(64, 6400.0f);
    for (int z = 0; z < 64; ++z) {
        for (int x = 0; x < 64; ++x) {
            hf.at(x, z) = z < 20 ? 100.0f : -50.0f;
        }
    }
    const glm::vec3 plane = terrain::open_sea_halfplane(hf, 0.0f);
    EXPECT_NEAR(plane.x, 0.0f, 1.0e-3f);
    EXPECT_NEAR(plane.y, 1.0f, 1.0e-3f);
    EXPECT_GT(plane.z, hf.world_z(19));
    EXPECT_LT(plane.z, hf.world_z(20));

    terrain::Heightfield land(16, 1600.0f);
    std::fill(land.data().begin(), land.data().end(), 10.0f);
    EXPECT_EQ(terrain::open_sea_halfplane(land, 0.0f), glm::vec3{0.0f});
}
