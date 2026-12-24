// Mundo «canon»: meseta árida diseccionada (Canyonlands, Gran Cañón). Nada se
// dibuja: una serie de capas horizontales duras y blandas se levanta en bloque
// y un río alóctono, que entra por un borde con el caudal de su cuenca
// exterior, se encaja hasta el nivel de base del borde opuesto. Los cantiles,
// los taludes, los bancos y las mesas salen de la erosión diferencial del LEM
// sobre esas capas.

#include "terrain/macro_priors.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace terrain {

namespace {

// Serie de referencia (de techo a muro), inspirada en la de Island in the
// Sky: Kayenta y Wingate forman la meseta y su cantil, Chinle y Moenkopi el
// talud, White Rim el banco blanco intermedio, Organ Rock otro talud y Cedar
// Mesa la garganta interior. Espesores en m, litología 0 = dura … 1 = blanda y
// resistencia relativa a talus_slope (45°).
struct Formation {
    float thickness_m;
    float lith;
    float strength;
};
constexpr std::array kFormations{
    Formation{45.0f, 0.30f, 1.6f},   // Kayenta: repisas
    Formation{110.0f, 0.00f, 4.0f},  // Wingate: cantil
    Formation{80.0f, 0.85f, 0.75f},  // Chinle: talud
    Formation{90.0f, 1.00f, 0.70f},  // Moenkopi: talud de lutita
    Formation{50.0f, 0.05f, 3.5f},   // White Rim: banco
    Formation{100.0f, 0.95f, 0.75f}, // Organ Rock: talud
    Formation{220.0f, 0.10f, 3.0f},  // Cedar Mesa: garganta interior
    Formation{400.0f, 0.45f, 1.6f},  // Elephant Canyon
};

// Miembros de cada formación: fracción de su espesor, color de la roca fresca
// y bancos. Miden menos que la celda del LEM, así que erosionan con la ley de
// su formación y solo se distinguen por el color.
struct Member {
    std::size_t formation;
    float fraction;
    glm::vec3 color;
    float bed_m;
    float bed_contrast;
};
constexpr std::array kMembers{
    Member{0, 0.35f, {0.60f, 0.43f, 0.35f}, 4.0f, 0.10f},  // repisa superior
    Member{0, 0.27f, {0.55f, 0.37f, 0.31f}, 2.5f, 0.14f},  // limolitas
    Member{0, 0.38f, {0.61f, 0.42f, 0.33f}, 4.0f, 0.10f},  // repisa inferior
    Member{1, 1.00f, {0.64f, 0.38f, 0.26f}, 26.0f, 0.05f}, // arenisca eólica masiva
    Member{2, 0.44f, {0.54f, 0.37f, 0.31f}, 4.0f, 0.16f},  // limolitas rojas
    Member{2, 0.12f, {0.56f, 0.46f, 0.37f}, 3.0f, 0.10f},  // Black Ledge
    Member{2, 0.44f, {0.50f, 0.40f, 0.34f}, 3.5f, 0.16f},  // arcillas grises
    Member{3, 0.36f, {0.49f, 0.29f, 0.22f}, 2.5f, 0.15f},  // lutita chocolate
    Member{3, 0.10f, {0.55f, 0.36f, 0.27f}, 2.0f, 0.10f},  // resalte
    Member{3, 0.54f, {0.48f, 0.28f, 0.21f}, 2.5f, 0.15f},  // lutita
    Member{4, 1.00f, {0.78f, 0.71f, 0.60f}, 9.0f, 0.05f},  // arenisca crema
    Member{5, 0.42f, {0.56f, 0.33f, 0.25f}, 4.0f, 0.13f},  // talud rojo
    Member{5, 0.10f, {0.60f, 0.39f, 0.29f}, 3.0f, 0.08f},  // resalte
    Member{5, 0.48f, {0.54f, 0.31f, 0.24f}, 4.0f, 0.13f},  // talud rojo
    Member{6, 0.25f, {0.74f, 0.62f, 0.50f}, 12.0f, 0.07f}, // arenisca clara
    Member{6, 0.06f, {0.57f, 0.36f, 0.28f}, 3.0f, 0.12f},  // capas rojas
    Member{6, 0.28f, {0.72f, 0.59f, 0.47f}, 12.0f, 0.07f}, // arenisca
    Member{6, 0.07f, {0.55f, 0.35f, 0.28f}, 3.0f, 0.12f},  // capas rojas
    Member{6, 0.34f, {0.70f, 0.58f, 0.47f}, 12.0f, 0.07f}, // arenisca
    Member{7, 0.07f, {0.50f, 0.45f, 0.40f}, 3.0f, 0.12f},  // margas
    Member{7, 0.93f, {0.55f, 0.50f, 0.45f}, 6.0f, 0.12f},  // alternancia
};
// Variación del espesor de cada capa entre seeds (fracción): cuencas
// sedimentarias distintas, misma sucesión.
constexpr float kThicknessJitter = 0.25f;
// El techo de la serie queda por encima del relieve inicial (±12 m de
// ondulación): la meseta arranca dentro de la primera capa.
constexpr float kTopAboveSurfaceM = 20.0f;
// Buzamiento regional (tanβ ≈ 0.3°) y pliegues suaves (±15 m a ~6 km): el
// Colorado Plateau es casi horizontal, pero una capa cambia de cota decenas
// de metros de un extremo al otro del recorte.
constexpr float kDipTan = 0.005f;
constexpr float kFoldAmpM = 15.0f;
constexpr float kFoldFreqPerKm = 0.17f;
// Cuenca exterior del río alóctono (m²), en área equivalente de la geometría
// hidráulica (hydraulic_geometry.h: lluvia de fachada húmeda y crecida de
// cauce lleno 15 veces la media). El Colorado en Moab lleva ~220 m³/s de
// media, pero es un río de deshielo: su crecida ordinaria ronda 7 veces la
// media, así que su cauce lleno equivale a la mitad de su área de caudal
// medio (~6·10⁹ m²). La lluvia local de 200-300 mm no daría ni un arroyo
// permanente: sin este aporte no hay cañón.
constexpr float kExteriorBasinM2 = 3.0e9f;
// Concavidad física de los ríos maduros (Flint: θ ≈ 0.45-0.5). La 0.22 de la
// isla la exagera para sostener cumbres; aquí un río de cuenca enorme tiene
// que quedar casi plano en el fondo del cañón y los cauces con cuenca
// avanzan mucho más deprisa que las paredes sin ella.
constexpr float kRiverConcavity = 0.5f;
// Erodibilidad relativa a la calibrada: fija cuánto del levantamiento ha
// consumido la red. Con 0.5 la disección quedaba en una franja estrecha junto
// al río; con 1.0 apenas quedaba meseta en el recorte.
constexpr float kAridErodibility = 0.8f;
// Área crítica de canalización ×8: en roca desnuda las paredes retroceden en
// bloque y solo las cuencas de verdad abren barrancos; con la de la isla
// cada pared se peinaba en barranquillos paralelos (espina de pez).
constexpr float kChannelAreaScale = 8.0f;
// Flexión del levantamiento: fracción del uplift sobre el eje del drenaje,
// distancia a la que alcanza el pleno y combado del eje (km de warp).
constexpr float kFlexFloor = 0.88f;
constexpr float kFlexWidthM = 6000.0f;
constexpr float kFlexWarpKm = 1.2f;
// Llanura previa: cuánto más alta queda lejos del eje (m) y pendiente del
// río antecedente hacia la salida (la de un río aluvial grande, ~0.1 %).
constexpr float kPlainFlankM = 45.0f;
constexpr float kPlainGradient = 0.001f;
// Diaclasas regionales: espaciado de la familia principal (la otra, ×1.6),
// semiancho de la zona fracturada, ganancia de K en ella y combado (km).
constexpr float kJointSpacingM = 700.0f;
constexpr float kJointHalfWidthM = 45.0f;
constexpr float kJointGain = 3.0f;
constexpr float kJointWarpKm = 0.12f;
// Semiancho (celdas) del desagüe del nivel de base en el borde de salida.
constexpr int kOutletHalfWidth = 1;
// Posición de la entrada y la salida a lo largo de su borde: centro ± esta
// fracción del lado (por seed).
constexpr float kPortJitter = 0.20f;

// Escalar determinista por seed en [-1, 1] aprox. (ruido en un punto fijo).
float seed_scalar(const Noise& noise, float a, float b) {
    return std::clamp(noise.fbm(glm::vec3{a, 0.0f, b}, 1) * 1.6f, -1.0f, 1.0f);
}

std::vector<Stratum> seeded_column(const Noise& noise) {
    std::array<float, kFormations.size()> thickness{};
    for (std::size_t k = 0; k < kFormations.size(); ++k) {
        const float j = seed_scalar(noise, 13.7f + 5.3f * static_cast<float>(k), -29.1f);
        thickness[k] = kFormations[k].thickness_m * (1.0f + kThicknessJitter * j);
    }
    std::vector<Stratum> layers;
    layers.reserve(kMembers.size());
    for (const Member& m : kMembers) {
        const Formation& f = kFormations[m.formation];
        layers.push_back({m.fraction * thickness[m.formation], f.lith, f.strength, m.color,
                          m.bed_m, m.bed_contrast});
    }
    return layers;
}

struct Port {
    int x = 0;
    int z = 0;
};

// Entrada y salida del río en bordes opuestos del dominio simulado, sobre el
// eje regional del drenaje (el rumbo tectónico de la seed).
std::array<Port, 2> river_ports(const Noise& noise, glm::vec2 axis, int sres) {
    const int last = sres - 1;
    const auto along = [&](float salt) {
        const float t = 0.5f + kPortJitter * seed_scalar(noise, salt, 71.3f);
        return std::clamp(static_cast<int>(std::lround(t * static_cast<float>(last))), 1,
                          last - 1);
    };
    const int a = along(3.1f);
    const int b = along(-8.4f);
    // La entrada va una celda hacia dentro: el LEM no difunde la fila del
    // borde, así que allí el cauce quedaba por debajo de su receptora difusa,
    // se convertía en un pit y el caudal exterior no salía de él.
    if (std::abs(axis.x) >= std::abs(axis.y)) {
        const bool east = axis.x > 0.0f; // el río corre hacia +x
        return {Port{east ? 1 : last - 1, a}, Port{east ? last : 0, b}};
    }
    const bool south = axis.y > 0.0f;
    return {Port{a, south ? 1 : last - 1}, Port{b, south ? last : 0}};
}

// Distancia (m) de un punto al segmento a-b.
float segment_distance(glm::vec2 p, glm::vec2 a, glm::vec2 b) {
    const glm::vec2 ab = b - a;
    const float t = std::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
    return glm::length(p - (a + t * ab));
}

struct Basin {
    std::vector<float> uplift;
    std::vector<float> plain_m; // llanura previa al levantamiento
};

// Cuenca regional del río antecedente. Uplift con flexión: kFlexFloor sobre
// el eje del drenaje (la recta entrada → salida, combada por un ruido de baja
// frecuencia) y 1 a kFlexWidthM de él; la meseta queda inclinada unas
// décimas de grado hacia el río y su drenaje es consecuente. La llanura de
// partida tiene la misma forma, más la pendiente del río hacia la salida: el
// río ya corría por su valle antes del levantamiento y lo mantiene mientras
// se encaja (por eso los meandros encajados), en vez de buscar un trazado
// nuevo entre el ruido de la superficie inicial.
Basin regional_basin(const PriorsContext& ctx, int sres, int margin, Port entry, Port exit) {
    const auto world_of = [&](int x, int z) {
        return glm::vec2{-ctx.cfg.size_m * 0.5f + static_cast<float>(x - margin) * ctx.macro_cell,
                         -ctx.cfg.size_m * 0.5f + static_cast<float>(z - margin) * ctx.macro_cell};
    };
    const glm::vec2 a = world_of(entry.x, entry.z);
    const glm::vec2 b = world_of(exit.x, exit.z);
    const float length = glm::length(b - a);
    const std::size_t n = static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres);
    Basin basin{std::vector<float>(n), std::vector<float>(n)};
    for (int z = 0; z < sres; ++z) {
        for (int x = 0; x < sres; ++x) {
            const glm::vec2 w = world_of(x, z);
            const glm::vec3 pw =
                ctx.noise.warp(glm::vec3{w.x / 1000.0f, 0.0f, w.y / 1000.0f}, kFlexWarpKm, 0.15f);
            const glm::vec2 p{pw.x * 1000.0f, pw.z * 1000.0f};
            const float t = std::clamp(segment_distance(p, a, b) / kFlexWidthM, 0.0f, 1.0f);
            const float flank = t * t * (3.0f - 2.0f * t);
            const float along = std::clamp(glm::dot(p - a, b - a) / (length * length), 0.0f, 1.0f);
            const std::size_t i = static_cast<std::size_t>(z) * sres + x;
            basin.uplift[i] = kFlexFloor + (1.0f - kFlexFloor) * flank;
            basin.plain_m[i] = kPlainFlankM * flank + kPlainGradient * (1.0f - along) * length;
        }
    }
    const bool exit_on_x_edge = exit.x == 0 || exit.x == sres - 1;
    for (int d = -kOutletHalfWidth; d <= kOutletHalfWidth; ++d) {
        const int x = exit_on_x_edge ? exit.x : exit.x + d;
        const int z = exit_on_x_edge ? exit.z + d : exit.z;
        basin.uplift[static_cast<std::size_t>(z) * sres + x] = 0.0f;
    }
    return basin;
}

// Zonas de fractura de una familia de diaclasas regionales en p (m): franjas
// paralelas de anchura kJointHalfWidthM, con un desplazamiento propio por
// franja y discontinuas a lo largo (segmentos de 1-3 km). Devuelve [0, 1].
float joint_set(const Noise& noise, glm::vec2 p, float angle, float spacing_m, float salt) {
    const glm::vec2 across{std::cos(angle), std::sin(angle)};
    const glm::vec2 along{-across.y, across.x};
    const float u = glm::dot(p, across) / spacing_m;
    const float v_km = glm::dot(p, along) / 1000.0f;
    float best = 0.0f;
    const float k0 = std::floor(u);
    for (float k = k0 - 1.0f; k <= k0 + 1.0f; k += 1.0f) {
        const float shift = 0.35f * noise.perlin(glm::vec3{k * 7.13f + salt, 0.5f, salt});
        const float d_m = std::abs(u - k - 0.5f - shift) * spacing_m;
        const float profile = std::exp(-(d_m * d_m) / (kJointHalfWidthM * kJointHalfWidthM));
        const float segment = noise.fbm(glm::vec3{v_km * 1.2f, k * 3.7f + salt, salt}, 2);
        best = std::max(best, profile * std::clamp((segment + 0.05f) / 0.25f, 0.0f, 1.0f));
    }
    return best;
}

// Multiplicador de erodibilidad de las diaclasas regionales: dos familias
// casi ortogonales (rumbo por seed). La roca fracturada se meteoriza y se
// arranca antes, así que los cañones laterales siguen las fracturas en
// tramos rectos con quiebros en ángulo, como en The Maze o en Needles, y los
// bloques que quedan entre ellas acaban de mesas y cerros testigo.
std::vector<float> joint_erodibility(const PriorsContext& ctx, int sres, int margin) {
    const float a1 = 3.14159265f * seed_scalar(ctx.noise, 91.7f, -12.4f);
    const float a2 = a1 + 1.5708f + 0.25f * seed_scalar(ctx.noise, -5.3f, 66.1f);
    std::vector<float> k(static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres));
    for (int z = 0; z < sres; ++z) {
        for (int x = 0; x < sres; ++x) {
            const glm::vec3 p_km{
                (-ctx.cfg.size_m * 0.5f + static_cast<float>(x - margin) * ctx.macro_cell) / 1000.0f,
                0.0f,
                (-ctx.cfg.size_m * 0.5f + static_cast<float>(z - margin) * ctx.macro_cell) / 1000.0f};
            const glm::vec3 pw = ctx.noise.warp(p_km, kJointWarpKm, 0.3f);
            const glm::vec2 p{pw.x * 1000.0f, pw.z * 1000.0f};
            const float zone = std::max(joint_set(ctx.noise, p, a1, kJointSpacingM, 17.0f),
                                        joint_set(ctx.noise, p, a2, 1.6f * kJointSpacingM, 43.0f));
            k[static_cast<std::size_t>(z) * sres + x] = 1.0f + kJointGain * zone;
        }
    }
    return k;
}

} // namespace

MacroPriors canyon_priors(const PriorsContext& ctx) {
    const int margin = std::max(
        1, static_cast<int>(std::lround(ctx.margin_frac * static_cast<float>(ctx.macro_res - 1))));
    const int sres = ctx.macro_res + 2 * margin;
    const std::size_t n = static_cast<std::size_t>(sres) * static_cast<std::size_t>(sres);

    MacroPriors p;
    p.res = sres;
    p.margin = margin;
    p.cliff.assign(static_cast<std::size_t>(ctx.macro_res) * ctx.macro_res, 0.0f);
    // Levantamiento epirogénico: el bloque sube casi en bloque, con una
    // flexión suave que lo deja algo más bajo sobre el eje regional del
    // drenaje. Solo el desagüe del borde de salida queda en el nivel de base.
    const auto [entry, exit] = river_ports(ctx.noise, ctx.axis, sres);
    Basin basin = regional_basin(ctx, sres, margin, entry, exit);
    p.uplift = std::move(basin.uplift);

    LemOptions& lem = p.lem;
    lem.concavity = kRiverConcavity;
    lem.erodibility = kAridErodibility;
    lem.channel_area_scale = kChannelAreaScale;
    lem.fracture_k = joint_erodibility(ctx, sres, margin);
    lem.export_drainage = true;
    lem.inflow_m2.assign(n, 0.0f);
    lem.inflow_m2[static_cast<std::size_t>(entry.z) * sres + entry.x] = kExteriorBasinM2;

    lem.strata.layers = seeded_column(ctx.noise);
    lem.strata.res = sres;
    lem.strata.top_m.resize(n);
    const float dip_angle = 3.14159265f * seed_scalar(ctx.noise, -44.2f, 17.9f);
    const glm::vec2 dip{std::cos(dip_angle), std::sin(dip_angle)};
    for (int z = 0; z < sres; ++z) {
        for (int x = 0; x < sres; ++x) {
            const float wx = -ctx.cfg.size_m * 0.5f + static_cast<float>(x - margin) * ctx.macro_cell;
            const float wz = -ctx.cfg.size_m * 0.5f + static_cast<float>(z - margin) * ctx.macro_cell;
            const glm::vec3 p_km{wx / 1000.0f, 0.0f, wz / 1000.0f};
            const float fold = ctx.noise.fbm(p_km * kFoldFreqPerKm + glm::vec3{61.4f, 0.0f, -3.8f}, 2);
            // La llanura es una superficie de arrasamiento sobre la capa dura
            // del techo: la meseta que quede intacta es esa misma capa.
            const std::size_t i = static_cast<std::size_t>(z) * sres + x;
            lem.strata.top_m[i] = kTopAboveSurfaceM + basin.plain_m[i]
                                + kDipTan * (wx * dip.x + wz * dip.y) + kFoldAmpM * fold;
        }
    }
    lem.initial_m = std::move(basin.plain_m);
    return p;
}

} // namespace terrain
