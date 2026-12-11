#pragma once

#include <cstdint>
#include <vector>

namespace terrain {

// Erosión glaciar por un manto de hielo en régimen estacionario sobre un
// relieve ya diseccionado por los ríos (grid cuadrado `res`², celda `cell_m`).
// El hielo no se pinta: se calcula su superficie, su caudal y su velocidad, y
// el lecho se rebaja en proporción a esa velocidad.
//
//  1. Margen: el borde del dominio y el mar abierto más hondo que el calado en
//     que el frente flota y se desprende (calving_depth_m). Si el dominio es
//     un tramo de costa bajo un inlandsis regional, el hielo entra por el
//     borde de tierra adentro con el caudal de su cuenca exterior y sale por
//     el de mar adentro (inflow_m2_yr).
//  2. Superficie de hielo plástico (Nye): la tensión basal ρ·g·H·|∇s| vale la
//     de fluencia, |∇s|·H = τ_y/(ρ·g), integrada desde el margen. El hielo
//     rellena los valles (cientos de metros), adelgaza sobre las mesetas y
//     las crestas y rebosa por los collados: el espesor sale del relieve.
//  3. Balance de masa por altitud de la superficie, b(z) = g·(z − ELA) acotado.
//  4. Caudal de balance: lo acumulado aguas arriba, repartido entre los
//     vecinos más bajos de la superficie en proporción a H³·Δs. El hielo
//     grueso del eje de un valle se lleva casi todo el caudal (dirección
//     topográfica: un valle más hondo capta más hielo y se ahonda más, lo que
//     concentra la erosión en pocos fiordos).
//  5. Erosión e = K·u, con u el caudal entre la sección, solo donde la base
//     está a la temperatura de fusión (hielo grueso): bajo el hielo delgado y
//     frío de las mesetas el relieve previo se conserva (erosión lineal
//     selectiva). La sobreexcavación queda acotada a una fracción del
//     espesor bajo el labio de la cubeta (umbral del fiordo).
//  6. Las paredes que el rebaje deja más empinadas que la rotura de la roca
//     (~55°) se desprenden sobre el hielo: el valle se ensancha en artesa a
//     medida que el eje se ahonda.
// Varias glaciaciones (ELA distinta cada una) y, dentro de cada una, pasos
// cortos que vuelven a resolver el hielo sobre el lecho ya rebajado. En grids
// de más de 512 celdas de lado el hielo se resuelve a media resolución o
// menos y el rebaje se devuelve interpolado.
struct GlacialParams {
    // Valor del lecho que corresponde al nivel del mar (la altitud es
    // lecho − sea_bed_m).
    float sea_bed_m = 0.0f;
    // Altitud (m sobre el mar) de la ELA de cada glaciación, en orden.
    std::vector<float> ela_m;
    // Duración efectiva de hielo en cada glaciación (años).
    float years_per_cycle = 15000.0f;
    // Gradiente del balance (m de hielo por año y por m de altitud), tope de
    // acumulación y de ablación (m/año).
    float balance_gradient = 0.007f;
    float accumulation_max = 2.0f;
    float ablation_max = 12.0f;
    // Tensión de fluencia del hielo en la base (Pa).
    float yield_stress_pa = 1.5e5f;
    // Profundidad del mar (m) desde la que el frente se desprende.
    float calving_depth_m = 150.0f;
    // Inlandsis regional que cruza el dominio (0 = casquete propio, con todo
    // el borde como margen). Con caudal de entrada, el hielo entra por los
    // bordes que miran contra `inflow_dir` (unitario, de tierra adentro hacia
    // el mar) con ese caudal por metro de frente (m²/año), sale por los
    // bordes que miran a favor y por el mar más hondo que calving_depth_m
    // conectado con ellos, con la superficie a `outlet_ice_m` sobre el mar
    // (> 0 si el manto sigue sobre la plataforma), y los bordes laterales
    // son líneas de flujo: no entra ni sale hielo por ellos.
    float inflow_m2_yr = 0.0f;
    float inflow_dir_x = 0.0f;
    float inflow_dir_z = 1.0f;
    float outlet_ice_m = 0.0f;
    // Espesores (m) entre los que la base pasa de fría (sin deslizamiento ni
    // erosión) a templada. Iguales (por defecto) = hielo templado en todo su
    // espesor, como un glaciar de valle alpino.
    float cold_base_thickness_m = 0.0f;
    float warm_base_thickness_m = 0.0f;
    // Rebaje del lecho por metro recorrido por el hielo (adimensional): 1e-4
    // da 5 mm/año con 50 m/año (Herman et al. 2015, ley lineal).
    float erosion_k = 1.0e-4f;
    // Sobreexcavación máxima bajo el labio, en fracción del espesor del hielo.
    float overdeepening_ratio = 0.5f;
    // Rebaje máximo por paso (m): acota cuánto cambia el valle entre dos
    // resoluciones del hielo.
    float max_step_erosion_m = 12.0f;
};

struct GlacialStats {
    int steps = 0;
    float max_ice_m = 0.0f;       // espesor máximo de hielo
    float max_erosion_m = 0.0f;   // mayor rebaje acumulado en una celda
    double eroded_m3 = 0.0;
    float glaciated_fraction = 0.0f; // fracción del dominio que tuvo hielo alguna vez
};

struct GlacialResult {
    std::vector<float> bed;     // lecho tras las glaciaciones (mismo grid)
    std::vector<float> ice_max; // espesor máximo de hielo por celda (m)
    GlacialStats stats;
};

[[nodiscard]] GlacialResult glaciate(const std::vector<float>& bed, int res, float cell_m,
                                     const GlacialParams& params);

} // namespace terrain
