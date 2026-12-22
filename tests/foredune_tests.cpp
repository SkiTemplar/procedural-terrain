#include "terrain/foredune.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// Playa recta en rampa del 3 %: mar al oeste, 80 m de arena y tierra firme.

namespace {

constexpr int kRes = 121;
constexpr float kSize = 240.0f; // celda de 2 m

struct Beach {
    terrain::Heightfield hf{kRes, kSize};
    terrain::ForeduneInput in;
};

std::size_t idx(int x, int z) {
    return static_cast<std::size_t>(z) * kRes + static_cast<std::size_t>(x);
}

Beach make_beach(glm::vec2 wind, float vigor) {
    Beach b;
    const std::size_t n = b.hf.data().size();
    b.in.sea.assign(n, 0);
    b.in.sand.assign(n, 0);
    b.in.anchor.assign(n, 0);
    b.in.keep.assign(n, 0);
    for (int z = 0; z < kRes; ++z) {
        for (int x = 0; x < kRes; ++x) {
            const float h = 0.06f * static_cast<float>(x - 20);
            b.hf.at(x, z) = h;
            b.in.sea[idx(x, z)] = h <= 0.0f ? 1 : 0;
            b.in.sand[idx(x, z)] = h > 0.0f && x < 60 ? 1 : 0;
            b.in.anchor[idx(x, z)] = x >= 60 ? 1 : 0;
        }
    }
    b.in.wind = wind;
    b.in.vigor = [vigor](float, float) { return vigor; };
    return b;
}

std::vector<float> sand_added(const Beach& before, const Beach& after) {
    std::vector<float> d(before.hf.data().size());
    for (std::size_t i = 0; i < d.size(); ++i) {
        d[i] = after.hf.data()[i] - before.hf.data()[i];
    }
    return d;
}

} // namespace

TEST(DunaCostera, ElCordonNaceDondeLaPlantaFrenaElViento) {
    const Beach before = make_beach({1.0f, 0.0f}, 1.0f);
    Beach b = before;
    const terrain::ForeduneStats s = terrain::build_foredunes(b.hf, b.in);
    const std::vector<float> d = sand_added(before, b);
    // Perfil a media playa: la cresta cae en la trasplaya, no en la orilla ni
    // tierra adentro, y mide unos metros.
    const auto row = d.begin() + static_cast<std::ptrdiff_t>(idx(0, 60));
    const auto crest = std::max_element(row, row + kRes) - row;
    EXPECT_GT(crest, 44);
    EXPECT_LT(crest, 68);
    EXPECT_GT(row[crest], 1.2f);
    EXPECT_LT(s.max_m, 6.0f);
    EXPECT_LT(row[30], 0.4f); // la playa de la rompiente sigue tendida
    EXPECT_LT(row[90], 0.05f); // y la arena no invade la tierra firme
    for (const float v : d) {
        EXPECT_GE(v, -1e-4f); // solo deposita
    }
}

TEST(DunaCostera, SinPlantaOConVientoDeTierraCreceMuchoMenos) {
    Beach open = make_beach({1.0f, 0.0f}, 1.0f);
    Beach bare = make_beach({1.0f, 0.0f}, 0.0f);
    Beach lee = make_beach({-1.0f, 0.0f}, 1.0f);
    const float full = terrain::build_foredunes(open.hf, open.in).max_m;
    EXPECT_LT(terrain::build_foredunes(bare.hf, bare.in).max_m, 0.5f * full);
    EXPECT_LT(terrain::build_foredunes(lee.hf, lee.in).max_m, 0.8f * full);
}

TEST(DunaCostera, RespetaCaucesYElTaludDeReposo) {
    const Beach before = make_beach({1.0f, 0.0f}, 1.0f);
    Beach b = before;
    for (int z = 55; z <= 65; ++z) {
        for (int x = 0; x < kRes; ++x) {
            b.in.keep[idx(x, z)] = 1;
        }
    }
    terrain::build_foredunes(b.hf, b.in);
    const std::vector<float> d = sand_added(before, b);
    float steepest = 0.0f;
    for (int x = 1; x < kRes - 1; ++x) {
        EXPECT_FLOAT_EQ(d[idx(x, 60)], 0.0f);
        steepest = std::max(steepest, std::abs(b.hf.at(x + 1, 30) - b.hf.at(x, 30)) / 2.0f);
    }
    EXPECT_LT(steepest, 0.75f);
}

TEST(DunaCostera, EsDeterminista) {
    Beach a = make_beach({0.8f, 0.6f}, 0.8f);
    Beach b = make_beach({0.8f, 0.6f}, 0.8f);
    terrain::build_foredunes(a.hf, a.in);
    terrain::build_foredunes(b.hf, b.in);
    EXPECT_EQ(a.hf.data(), b.hf.data());
}
