#pragma once

#include <glm/vec2.hpp>

#include <cstddef>
#include <vector>

// Motor de construcción de un edificio volcánico por erupciones simuladas
// (T9). El cono no se dibuja: crece por la suma de coladas de lava (autómata
// de flujo de Bingham con enfriamiento, tipo MAGFLOW), caída de piroclastos
// (depósito balístico y de pluma relajado a su ángulo de reposo), cráteres
// excavados por explosiones y colapsos de cumbre, y se disecciona entre
// erupciones con stream power y difusión cuya erodibilidad depende de la edad
// de la superficie. Todo trabaja sobre un grid cuadrado propio, sin OpenGL.
namespace terrain::volcanic {

// Superficie del edificio en un grid de trabajo res² de celda cell_m.
struct Edifice {
    int res = 0;
    float cell_m = 1.0f;
    std::vector<float> ground;    // cota de la superficie (m)
    std::vector<float> loose_m;   // piroclasto suelto en superficie (m, ⊂ ground)
    std::vector<float> born_yr;   // instante de la historia en que se formó la superficie
    std::vector<float> lithology; // 0 lava … 0.5 sustrato … 1 piroclasto

    Edifice() = default;
    Edifice(int res_, float cell_m_, float substrate_born_yr);

    [[nodiscard]] std::size_t idx(int x, int z) const noexcept {
        return static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
             + static_cast<std::size_t>(x);
    }
    [[nodiscard]] bool inside(int x, int z) const noexcept {
        return x >= 0 && z >= 0 && x < res && z < res;
    }
    [[nodiscard]] double volume_m3() const;
};

// Ventana rectangular del grid (inclusiva), para acotar el trabajo local.
struct Window {
    int x0 = 0;
    int z0 = 0;
    int x1 = -1;
    int z1 = -1;
    [[nodiscard]] bool empty() const noexcept { return x1 < x0 || z1 < z0; }
};

// ---- Coladas de lava ----

// Reología de una andesita basáltica (valores efectivos): umbral de fluencia
// y viscosidad crecen exponencialmente al enfriarse (Ishihara et al. 1990,
// la forma que usa MAGFLOW) y el enfriamiento es radiativo por la fracción de
// superficie incandescente (la costra aísla el resto). Las márgenes delgadas
// se enfrían antes que el canal central, se detienen y quedan como levées; el
// canal se vacía cuando cesa la emisión.
struct LavaRheology {
    float density = 2500.0f;          // kg/m³
    float heat_capacity = 1150.0f;    // J/(kg·K)
    float emissivity = 0.95f;
    float hot_fraction = 0.01f;       // fracción de superficie que radia a T de núcleo
    float vent_temp_k = 1370.0f;
    float solidus_k = 1250.0f;
    // Umbral de fluencia de andesita (Moore 1987: 1e4-1e5 Pa): fija el perfil
    // estático del margen (h² = 2τy/ρg, Hulme 1974) y con él el ancho y el
    // espesor de la colada (~250 m × 25 m para 2·10⁷ m³ en 7°).
    float yield_vent_pa = 5.0e4f;
    float yield_decades_per_k = 0.004f;
    float viscosity_vent_pas = 3.0e6f;
    float viscosity_decades_per_k = 0.02f;
    // Ángulo de reposo de la autobrecha de bloques que cubre frentes y
    // márgenes de una colada de bloques/aa (tan ~35°): la colada recién
    // parada no sostiene a escala de celda una pendiente mayor, y es lo que
    // acota la pendiente del cono alto que construyen las coladas.
    float front_repose_tan = 0.70f;
};

struct LavaEruption {
    glm::vec2 vent{0.0f};         // posición de la boca en celdas (fraccionaria)
    float vent_radius_cells = 1.5f;
    double volume_m3 = 0.0;       // volumen de lava emitido (DRE)
    float rate_m3s = 50.0f;       // tasa de emisión media
    float time_yr = 0.0f;         // instante de la historia
};

struct LavaFlowReport {
    double emitted_m3 = 0.0;
    double exported_m3 = 0.0;     // lava que salió por el borde del grid
    int steps = 0;
    float runout_m = 0.0f;        // distancia máxima de la boca a lava solidificada
    float max_thickness_m = 0.0f; // espesor solidificado máximo de esta colada
};

// Emite la colada desde la boca, la deja fluir y enfriarse hasta que se
// detiene y solidifica sobre `ed.ground` (edad = time_yr, litología lava).
// El frente de bloques se relaja a su ángulo de reposo. Conserva masa:
// Δvolumen(ground) = emitted − exported.
LavaFlowReport erupt_lava(Edifice& ed, const LavaEruption& ev,
                          const LavaRheology& rheo = {});

// ---- Piroclastos ----

// Caída de piroclastos de una erupción explosiva: fracción balística (anillo
// alrededor de la boca, alcance típico ballistic_range_m) y fracción de
// pluma (espesor e-plegado con la distancia, Pyle 1989, estirado a sotavento
// por el viento). Los kernels se normalizan sobre el plano infinito: lo que
// cae fuera del grid sale del dominio. Después se relaja a su ángulo de reposo.
struct TephraEruption {
    glm::vec2 vent{0.0f};          // celdas
    double volume_m3 = 0.0;        // volumen del depósito (bulk)
    float ballistic_frac = 0.5f;
    float ballistic_range_m = 150.0f;
    float plume_decay_m = 1500.0f; // longitud e-plegada a barlovento
    float elongation = 2.0f;       // estiramiento de la pluma a sotavento (≥1)
    glm::vec2 wind_to{1.0f, 0.0f}; // hacia dónde sopla (unitario, ejes del grid)
    float time_yr = 0.0f;
};

struct TephraDeposit {
    Window window;              // celdas con depósito apreciable (para relajar)
    double deposited_m3 = 0.0;  // lo que cayó dentro del grid
};

TephraDeposit deposit_tephra(Edifice& ed, const TephraEruption& ev);

// Cráter de explosión: excava un paraboloide de radio y profundidad dados y
// devuelve el volumen arrancado (que la misma erupción reparte como líticos).
double excavate_crater(Edifice& ed, glm::vec2 center, float radius_m, float depth_m,
                       float time_yr);

// Planta de la falla anular de un colapso: radio medio, alargamiento en la
// dirección axis_rad (cos 2θ) y lóbulos de orden 3.
struct PitShape {
    float radius_m = 300.0f;
    float elongation = 0.0f;
    float axis_rad = 0.0f;
    float lobes = 0.0f;
    float lobe_phase = 0.0f;
};

// Colapso de cumbre tras vaciar el reservorio somero: hundimiento en pistón
// dentro de la falla anular (paredes verticales, que después fallan).
// Devuelve el volumen hundido.
double collapse_pit(Edifice& ed, glm::vec2 center, const PitShape& shape, float depth_m,
                    float time_yr);

// Relajación a ángulo de reposo dentro de `win` (ampliada lo necesario):
// el piroclasto suelto desliza por encima de repose_tan; la superficie
// formada en `fresh_yr` (paredes recién excavadas, frentes de colada) —o
// cualquiera, con every_wall— falla por encima de wall_tan y su derrubio
// pasa a suelto con fecha fresh_yr. Conserva masa.
void relax_slopes(Edifice& ed, Window win, float fresh_yr, float repose_tan,
                  float wall_tan, bool every_wall = false);

// ---- Erosión entre erupciones ----

// Stream power implícito (Braun y Willett 2013) con deposición de sedimento
// (Yuan et al. 2019) y difusión de ladera, sin uplift. La erodibilidad sale
// de la superficie: la lava recién solidificada infiltra toda la lluvia y no
// tiene red de drenaje (K → 0); su K crece al meteorizarse (escala
// weathering_yr) y el piroclasto suelto es erodible desde el primer día.
// Los cráteres y cubetas cerradas no se rellenan: retienen el sedimento que
// les llega.
struct ErosionParams {
    float k_weathered = 6.0e-6f;  // 1/año, lava meteorizada y sustrato (m = 0.5)
    float k_loose = 3.0e-5f;      // piroclasto suelto
    float weathering_yr = 8000.0f;
    float area_exponent = 0.5f;
    float deposition_g = 1.6f;    // G de Yuan; mediana natural (Guérit et al. 2019)
    // Reptación y salpicadura sobre ceniza y escoria sueltas (no cohesivas):
    // fija el espaciado de los barrancos frente a la incisión.
    float diffusion_m2_yr = 0.05f;
    // Pendiente crítica de un talud de lavas y piroclastos alterados (~50°):
    // por encima falla en deslizamientos al final de cada episodio.
    float critical_tan = 1.2f;
    float max_step_yr = 500.0f;
};

struct ErosionFields {
    std::vector<float> rate_m_yr;   // denudación media del último episodio
    std::vector<float> alluvium_m;  // espesor de sedimento depositado acumulado
};

void erode_edifice(Edifice& ed, float years, float now_yr, const ErosionParams& p,
                   ErosionFields& fields);

} // namespace terrain::volcanic
