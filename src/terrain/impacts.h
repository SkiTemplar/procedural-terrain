#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Mecánica de cráteres de impacto para los mundos sin atmósfera (Luna): la
// forma de cada cráter fresco sale de las relaciones morfométricas medidas en
// la Luna (Pike 1977), el número y el tamaño de los impactos de la función de
// producción y la cronología lunares (Neukum 1983, 2001), y la degradación de
// la difusión topográfica (Fassett y Thomson 2014). Aquí no hay terreno ni
// paleta: solo el modelo físico, testeable a cualquier resolución.
namespace terrain::impacts {

// Morfometría de un cráter fresco de diámetro D (borde a borde).
struct CraterShape {
    float radius_m = 0.0f;   // radio del borde
    float depth_m = 0.0f;    // profundidad del suelo bajo la cresta del borde
    float rim_m = 0.0f;      // altura de la cresta sobre el terreno previo
    float floor_frac = 0.0f; // radio del suelo plano / radio (0 = cuenco simple)
};

// Diámetro de transición simple → complejo en la Luna (Pike 1977).
inline constexpr float kComplexTransitionM = 15000.0f;
// Alcance del manto de eyecta en radios: más allá queda < 1 % del borde.
inline constexpr float kEjectaReachRadii = 5.0f;

[[nodiscard]] CraterShape crater_shape(float diameter_m) noexcept;

// Cota del cráter fresco relativa al terreno previo a la distancia x (en
// radios del borde): cuenco bajo el borde, cresta redondeada y manto de
// eyecta que decae como x^-3 (McGetchin et al. 1973) hasta el alcance.
[[nodiscard]] float crater_profile(const CraterShape& shape, float x) noexcept;

// Fracción del relieve previo (sobre el plano regional) que sobrevive dentro
// del cráter a la distancia x: 0 en el fondo (obliterado), 1 en el borde.
[[nodiscard]] float inheritance(float x) noexcept;

struct Impact {
    float x_m = 0.0f; // centro en coordenadas de mundo
    float z_m = 0.0f;
    float diameter_m = 0.0f;
    float age_ga = 0.0f; // edad del impacto (Ga antes del presente)
};

// Superficie sobre la que actúan los impactos: un grid cuadrado res² cuya
// celda (0,0) está en (origin_m, origin_m). `exposure_age` (edad de la última
// exposición del material en superficie, Ga) y `composition` (0 = tierras
// altas anortosíticas, 1 = basalto de mar) son opcionales: vacíos = no se
// siguen.
struct Surface {
    int res = 0;
    float cell_m = 1.0f;
    float origin_m = 0.0f;
    std::span<float> height;
    std::span<float> exposure_age;
    std::span<float> composition;
};

// Espesor de eyecta (m) a partir del cual el material en superficie es el
// recién excavado (se resetea su edad de exposición y su composición).
inline constexpr float kFreshBlanketM = 0.5f;

// Aplica un impacto: excava el cuenco sobre el plano regional ajustado al
// terreno previo (respeta su pendiente), oblitera el relieve de dentro y
// deposita borde y eyecta sobre lo que hay fuera. `parallel` reparte las
// filas de la ventana entre hilos (resultado idéntico al secuencial).
void apply_impact(Surface& surface, const Impact& impact, bool parallel);

// Radio de la ventana que toca un impacto, en celdas.
[[nodiscard]] float impact_reach_cells(const Impact& impact, float cell_m) noexcept;

// Aplica un lote de impactos contemporáneos (misma época). Los grandes, en
// orden cronológico con las filas en paralelo; los pequeños, por teselas de
// cuatro colores: dentro de un color ninguna ventana se solapa, así que el
// resultado no depende del número de hilos.
void apply_batch(Surface& surface, std::span<const Impact> batch);

// Cronología lunar de Neukum: número acumulado de cráteres de D ≥ 1 km por
// km² sobre una superficie de edad T (Ga).
[[nodiscard]] double neukum_n1(double age_ga) noexcept;
// Inversa de neukum_n1 en [0, max_age_ga].
[[nodiscard]] double neukum_age(double n1_per_km2, double max_age_ga) noexcept;

// Dosis de difusión (κ·t, m²) acumulada desde hace `age_ga` hasta hoy. La
// jardinería la hacen los impactos pequeños, así que su ritmo sigue al flujo
// de impactos: κ(t) = κ_hoy · flujo(t) / flujo_hoy. Una superficie del
// bombardeo temprano (4 Ga) acumula ~90 veces la dosis de 1 Ga a ritmo actual.
[[nodiscard]] double degradation_dose_m2(double age_ga, double kappa_now_m2_per_myr) noexcept;

// Función de producción en ley de potencias por tramos: N(>D) ∝ D^-slope.
struct ProductionFunction {
    double n1_per_km2 = 0.25;    // N(>1 km) por km² de toda la historia
    double knee_m = 1000.0;      // cambio de pendiente
    double slope_small = 3.0;    // pendiente acumulada bajo el codo
    double slope_large = 2.0;    // pendiente acumulada sobre el codo
};

// Densidad acumulada N(>D) por km² de la historia completa.
[[nodiscard]] double cumulative_density(const ProductionFunction& pf,
                                        double diameter_m) noexcept;

struct HistoryParams {
    float domain_m = 10000.0f;     // lado del recorte (centrado en el origen)
    float min_diameter_m = 10.0f;
    float max_diameter_m = 120000.0f;
    float surface_age_ga = 4.1f;   // la historia arranca aquí
    ProductionFunction production;
    // Difusividad topográfica actual (m²/Myr, degradation_dose_m2). Un
    // impacto cuyo cráter la difusión borra antes del presente (√dosis >
    // erase_ratio·D) no se genera: su huella ya no existe. κ = 0 desactiva el
    // descarte (historia completa).
    float diffusivity_m2_per_myr = 0.0f;
    float erase_ratio = 0.6f;
    std::uint64_t seed = 0;
};

// Historia de impactos en orden cronológico (del más viejo al más joven).
// Los centros se reparten uniformes en el recorte ampliado por el alcance de
// la eyecta de cada tamaño: entran los impactos lejanos cuyo borde o eyecta
// alcanza el recorte. Cada octava de diámetro usa su propio flujo aleatorio,
// así que los cráteres grandes no cambian al cambiar el diámetro mínimo.
[[nodiscard]] std::vector<Impact> sample_history(const HistoryParams& params);

// Difusión topográfica ∂h/∂t = κ∇²h con flujo nulo en el borde, implícita
// por direcciones alternas (Euler implícito por filas y por columnas):
// estable con cualquier paso. kappa_t_m2 = κ·Δt.
void diffuse(std::span<float> height, int res, float cell_m, float kappa_t_m2);

// Inundación de lava: las celdas por debajo de `level` conectadas con el
// borde del recorte (lava que entra desde fuera) o con el punto más bajo
// (lava que asciende por fracturas) quedan a esa cota. Devuelve cuántas.
std::size_t flood_lava(Surface& surface, float level, float age_ga);

} // namespace terrain::impacts
