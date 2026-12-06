#pragma once

#include <cstdint>
#include <vector>

namespace terrain {

// Erosión glaciar de estado cuasi estacionario sobre un relieve ya diseccionado
// por los ríos (grid cuadrado `res`², celda `cell_m`). El hielo no se pinta: se
// calcula su caudal, su espesor y su deslizamiento, y el lecho se rebaja en
// proporción a la velocidad de deslizamiento.
//
//  1. Balance de masa por altitud, b(z) = g·(z − ELA) acotado: acumulación sobre
//     la línea de equilibrio (ELA) y ablación bajo ella (también sobre el mar).
//  2. Caudal de hielo Q por enrutado D8 sobre el lecho RELLENO hasta los
//     desagües del borde: el hielo sale de una sobreexcavación porque su
//     superficie, no el lecho, manda la dirección (sin lagos-pozo atrapando
//     el flujo, el fallo del intento N4 de la isla). Q se reparte hacia abajo
//     y se consume en la zona de ablación, así que la lengua termina donde su
//     caudal se agota: el clima fija hasta dónde baja el hielo.
//  3. Espesor por cierre de flujo (ley de Glen, aproximación de hielo somero):
//     en cada nodo del cauce de hielo se busca la cota de superficie s tal que
//     la sección transversal (las celdas que desaguan en ese nodo) deje pasar
//     Q con q = Γ·H^(n+2)·S^n. La anchura del glaciar sale del propio valle,
//     no de un perfil impuesto; el valle ancho y la lengua tributaria delgada
//     salen de que el mismo caudal ocupa más o menos sección.
//  4. Deslizamiento de Budd: u_b ∝ τ^3/N, con τ = ρ·g·H·S acotada por la
//     plasticidad del hielo (τ_y ≈ 150 kPa) y N = ρ·g·H la presión efectiva.
//     Al saturar τ el deslizamiento CAE con el espesor: el rebaje máximo no
//     está en el centro del valle sino en los flancos, de modo que el fondo
//     se aplana y las paredes se verticalizan (artesa) en vez de ahondar un
//     tajo en V.
//  5. Erosión e = K·u_b rebajando el lecho, limitada por la sobreexcavación
//     que un hielo de ese espesor puede sostener bajo el labio de la cubeta
//     (umbral): el hielo supera una contrapendiente de a lo sumo una fracción
//     de su espesor.
// Varias glaciaciones (ELA distinta cada una) y, dentro de cada una, pasos
// cortos que vuelven a resolver el hielo sobre el lecho ya rebajado: la
// realimentación hielo-valle (un valle hondo capta más hielo) es la que
// concentra la erosión en pocos fiordos.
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
    // Tensión basal máxima del hielo (Pa): plasticidad.
    float yield_stress_pa = 1.5e5f;
    // Rebaje del lecho por metro de deslizamiento (adimensional): 1e-4 da
    // 5 mm/año con 50 m/año de deslizamiento (Herman et al. 2015, ley lineal).
    float erosion_k = 1.0e-4f;
    // Sobreexcavación máxima bajo el labio, en fracción del espesor del hielo.
    float overdeepening_ratio = 0.5f;
    // Caudal de hielo (m³/año) desde el que una celda es cauce con espesor
    // propio: por debajo es ladera que cuelga del cauce al que desagua.
    float min_channel_flux = 2.0e5f;
    // Rebaje máximo por paso (m): acota cuánto cambia el valle entre dos
    // resoluciones del hielo.
    float max_step_erosion_m = 12.0f;
    // Pendiente mínima de la superficie del hielo (rad/1): sin ella el hielo
    // sobre una meseta plana saldría infinitamente grueso.
    float min_surface_slope = 0.005f;
    // Tramo (m) sobre el que se promedia la pendiente de la superficie: el
    // acoplamiento longitudinal del hielo la suaviza a unas pocas veces su
    // espesor.
    float slope_reach_m = 600.0f;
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
