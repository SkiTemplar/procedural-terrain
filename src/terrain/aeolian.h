#pragma once

#include <cstdint>
#include <vector>

namespace terrain::aeolian {

// Transporte eólico de arena por autómata celular de losas (Werner 1995,
// Geology 23: 1107-1110) sobre un sustrato rocoso no erosionable:
// - una losa de arena que el viento arranca salta a sotavento una longitud
//   fija y se deposita con probabilidad `p_sand` sobre arena y `p_bare`
//   sobre roca desnuda; si no se deposita, sigue saltando;
// - la zona de sombra de viento (por debajo de la recta a `shadow_deg`
//   desde la cresta de barlovento) ni se erosiona ni deja pasar: en ella la
//   losa se deposita siempre;
// - la arena que supera el ángulo de reposo (`repose_deg`) avalancha cuesta
//   abajo.
// El dominio es PERIÓDICO (toro): lo que sale por un borde entra por el
// opuesto y la masa de arena se conserva exactamente (losas enteras).
//
// Variante síncrona: en cada paso todas las celdas deciden a la vez si
// sueltan una losa (probabilidad `erode_prob`) a partir del estado al inicio
// del paso, y los depósitos se suman con enteros. El RNG es un hash de
// (semilla, paso, celda, salto): el resultado no depende del número de hilos
// ni del orden de ejecución.

// Modo del régimen de viento: dirección HACIA la que sopla (unitaria, ejes
// x/z del mapa) y fracción del tiempo que sopla.
struct WindMode {
    float to_x = 1.0f;
    float to_z = 0.0f;
    float weight = 1.0f;
};

struct WernerParams {
    int res = 0;            // lado del grid periódico
    float cell_m = 10.0f;   // metros por celda
    // La arena se guarda en enteros de `unit_m` (coma fija): las sumas de
    // depósitos son exactas y conmutativas, y la masa se conserva al bit.
    float unit_m = 0.05f;
    float slab_m = 1.0f;    // espesor de la losa que arranca el viento
    float hop_m = 40.0f;    // longitud de salto de una losa sobre llano
    // Aceleración del viento al remontar (Momiji et al. 2000): el salto se
    // alarga un factor (1 + speedup·Δh), con Δh la cota sobre la superficie
    // media en `speedup_radius_m`. La arena de la parte alta de barlovento
    // viaja más lejos: la cara de barlovento se tiende y se alarga.
    float speedup = 0.0f;   // 1/m
    // La misma aceleración sobre la probabilidad de arranque (el caudal de
    // saturación crece hacia la cresta y la cara de barlovento se erosiona
    // entera, no solo en su pie).
    float erosion_speedup = 0.0f; // 1/m
    float speedup_radius_m = 250.0f;
    // La tensión del viento se adelanta a la forma: su máximo cae a
    // barlovento de la cresta. Término en fase con la pendiente a lo largo
    // del viento (Jackson y Hunt 1975), en metros de altura equivalente por
    // unidad de pendiente: barlovento se erosiona, sotavento recibe.
    float speedup_slope_m = 0.0f;
    // Reptación: fracción del desnivel con cada vecina ortogonal que la arena
    // repta por paso (difusión; alisa el ruido de losa a escala de celda).
    float creep = 0.0f;
    // La reptación solo actúa en pendientes tendidas: en la cara de
    // avalancha manda el flujo granular (avalancha), no la reptación.
    float creep_max_tan = 10.0f;
    // Si está activo, el corte anterior se mide sobre la superficie suavizada
    // (gaussiana de 2 celdas) y no entre celdas vecinas, y solo protege lo que
    // cae a sotavento: una cara de avalancha sigue siendo empinada tras
    // suavizar, un escalón suelto de losas en una ladera tendida no, y así
    // repta en vez de quedar congelado.
    bool creep_smooth_gate = false;
    float p_sand = 0.6f;    // probabilidad de depósito sobre arena
    float p_bare = 0.4f;    // probabilidad de depósito sobre roca desnuda
    float shadow_deg = 15.0f;
    float repose_deg = 33.0f;
    float erode_prob = 0.25f; // fracción de celdas expuestas que sueltan losa por paso
    int steps = 1000;
    // Pasos de un ciclo completo del régimen de viento: cada modo sopla una
    // fracción del ciclo proporcional a su peso. Más corto que el tiempo de
    // reconstrucción de una duna: la forma responde al régimen neto.
    int cycle_steps = 40;
    std::uint32_t seed = 1;
    std::vector<WindMode> modes{WindMode{}};
};

// Ejecuta el autómata. `sand` en unidades de `unit_m` por celda (se
// modifica); `bedrock` en metros (vacío = llano a cota 0). Devuelve las
// unidades movidas por el viento.
std::uint64_t run_werner(std::vector<std::int32_t>& sand,
                         const std::vector<float>& bedrock,
                         const WernerParams& p);

// Modo de viento activo en el paso `step` según el ciclo del régimen.
[[nodiscard]] std::size_t active_mode(const WernerParams& p, int step);

// Relaja la arena por encima del ángulo de reposo sobre un grid de alturas
// continuo (metros): solo se mueve arena (`sand_m`), el sustrato no. Bordes
// cerrados (sin flujo). Iteraciones síncronas con reparto conservativo.
// Devuelve las iteraciones usadas.
int relax_repose(std::vector<float>& sand_m, const std::vector<float>& bedrock,
                 int res, float cell_m, float repose_tan, int max_iters);

// Borde de cresta (brink) a resolución fina. El autómata resuelve la duna a
// ~10 m y la interpolación redondea el remate donde la cara de barlovento se
// encuentra con la de avalancha. El borde real es la intersección de los
// dos flancos: en cada celda de arena se prolongan linealmente el flanco de
// barlovento y el de sotavento (dos muestras a `reach_m` y 2·`reach_m` a lo
// largo del viento) y, si su mínimo queda por encima del relieve (remate
// convexo), se rellena hasta él con un tope de `max_fill_m`. Solo actúa
// donde barlovento sube y sotavento cae a más de 20° (un borde de cara de
// avalancha); en llanos, laderas y vaguadas no cambia nada. Devuelve los m³ añadidos; la
// relajación al reposo que debe seguir reparte lo que quede empinado.
double sharpen_brinks(std::vector<float>& sand_m, const std::vector<float>& bedrock, int res,
                      float cell_m, float to_x, float to_z, float reach_m, float max_fill_m);

// Métricas de forma de un campo de dunas (para tests y volcados).
struct ErgMetrics {
    float sand_area_frac = 0.0f;   // fracción del área con arena > umbral
    float max_sand_slope_deg = 0.0f;
    float slip_face_frac = 0.0f;   // fracción del área de arena a 30-34°
    float over_repose_frac = 0.0f; // fracción del área de arena a > 35°
    float lee_mean_slope_deg = 0.0f;   // caras orientadas a sotavento
    float stoss_mean_slope_deg = 0.0f; // caras orientadas a barlovento
    float dune_height_p50_m = 0.0f; // altura de duna (cresta − interduna)
    float dune_height_p95_m = 0.0f;
    float wavelength_m = 0.0f;     // espaciado dominante a lo largo del viento
    float mean_sand_m = 0.0f;
};

// `to_x/to_z` = dirección resultante del transporte. Las pendientes se
// miden con diferencias centradas sobre bedrock + sand_m, excluyendo un
// marco de 2 celdas.
[[nodiscard]] ErgMetrics measure_erg(const std::vector<float>& sand_m,
                                     const std::vector<float>& bedrock, int res,
                                     float cell_m, float to_x, float to_z);

} // namespace terrain::aeolian
