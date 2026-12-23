// Auditoría de los mundos a tamaño de juego y con semillas distintas de la del
// preset. Tarda minutos, así que solo corre a petición:
//   PT_AUDIT_CACHES=<dir>/<prefijo>   audita <prefijo><mundo>.bin
//   PT_AUDIT_WORLDS=a,b               limita los mundos (se pueden repartir)
//   PT_AUDIT_VIEWS=8                 imprime tomas sobre los ríos
//   PT_AUDIT_SEEDS=1,2,3              genera cada mundo a PT_AUDIT_RES (1024)
#include "world_audit.h"

#include "terrain/preset.h"
#include "terrain/world_cache.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr const char* kWorlds[] = {"isla-canonica", "cordillera", "fiordos", "volcan", "canon",
                                   "selva",         "dunas",      "marte",   "luna"};

terrain::TerrainConfig config_of(const std::string& world) {
    const auto preset = terrain::load_preset(std::string(PT_PRESET_DIR) + "/" + world + ".json");
    EXPECT_TRUE(preset) << world;
    return preset ? preset->config : terrain::TerrainConfig{};
}

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v != nullptr ? v : "";
}

// Mundos pedidos en PT_AUDIT_WORLDS, o todos.
std::vector<std::string> worlds() {
    std::vector<std::string> out;
    std::istringstream list(env("PT_AUDIT_WORLDS"));
    for (std::string w; std::getline(list, w, ',');) {
        out.push_back(w);
    }
    return out.empty() ? std::vector<std::string>(std::begin(kWorlds), std::end(kWorlds)) : out;
}

void audit_world(const std::string& name, const terrain::TerrainData& data) {
    audit::print(name, audit::run(data));
    if (const std::string n = env("PT_AUDIT_VIEWS"); !n.empty()) {
        audit::views(data, std::stoi(n));
    }
    std::istringstream points(env("PT_AUDIT_DUMP")); // "x z x z ..." en metros
    for (float x = 0.0f, z = 0.0f; points >> x >> z;) {
        audit::dump(data, x, z, 7);
    }
}

} // namespace

// Lo que ningún mundo de montaña puede tener, a la resolución que se paga en
// cada batería. Sin shape_torrent_sections falla (ver el mensaje del commit).
class AuditoriaMontana : public ::testing::TestWithParam<const char*> {};

TEST_P(AuditoriaMontana, SinErroresDeGeneracion) {
    terrain::TerrainConfig cfg = config_of(GetParam());
    cfg.resolution = 512;
    const audit::Report r = audit::run(terrain::generate(cfg));
    audit::print(GetParam(), r);
    ASSERT_GT(r.axis_cells, 500u);
    EXPECT_EQ(r.at("no finito").cells, 0u);
    EXPECT_EQ(r.at("rio sin receptora").cells, 0u);
    EXPECT_EQ(r.at("rio a seco").cells, 0u);
    EXPECT_EQ(r.at("lago inclinado").cells, 0u);
    // Queda alguna orilla en terreno que ya era más bajo que el río; con celdas
    // de 20 m, más que a tamaño de juego.
    EXPECT_LT(r.at("agua flotando").cells * 100, r.river_cells * 2);
}

INSTANTIATE_TEST_SUITE_P(Mundos, AuditoriaMontana,
                         ::testing::Values("isla-canonica", "cordillera", "fiordos", "volcan"));

TEST(Auditoria, MundosEnCache) {
    const std::string prefix = env("PT_AUDIT_CACHES");
    if (prefix.empty()) {
        GTEST_SKIP() << "sin PT_AUDIT_CACHES";
    }
    for (const std::string& world : worlds()) {
        const auto data = terrain::load_world_cache(prefix + world + ".bin", config_of(world));
        if (!data) {
            std::printf("== %s: sin caché válida\n", world.c_str());
            continue;
        }
        audit_world(world, *data);
    }
}

TEST(Auditoria, OtrasSemillas) {
    const std::string seeds = env("PT_AUDIT_SEEDS");
    if (seeds.empty()) {
        GTEST_SKIP() << "sin PT_AUDIT_SEEDS";
    }
    const std::string res = env("PT_AUDIT_RES");
    for (const std::string& world : worlds()) {
        std::istringstream list(seeds);
        for (std::string seed; std::getline(list, seed, ',');) {
            terrain::TerrainConfig cfg = config_of(world);
            cfg.seed = static_cast<decltype(cfg.seed)>(std::stoul(seed));
            cfg.resolution = res.empty() ? 1024 : std::stoi(res);
            audit_world(world + " semilla " + seed, terrain::generate(cfg));
        }
    }
}
