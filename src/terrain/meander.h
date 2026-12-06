#pragma once

// Migración de meandros por curvatura (Ikeda, Parker y Sawai 1981; Howard y
// Knutson 1984; implementación de referencia: meanderpy, Sylvester et al.
// 2019). El eje del cauce es una polilínea que se desplaza en su normal con
// una tasa que depende de la curvatura local y, sobre todo, de la curvatura
// AGUAS ARRIBA ponderada con decaimiento exponencial: el flujo secundario de
// una curva tarda en ajustarse, así que la erosión máxima de la orilla
// exterior queda desfasada aguas abajo del vértice y las curvas crecen y
// migran hacia el valle. Cuando dos tramos se tocan (corta de cuello), el
// meandro queda abandonado.
//
// No conoce rejillas ni el resto del pipeline: trabaja en metros.

#include <glm/vec2.hpp>

#include <functional>
#include <vector>

namespace terrain::meander {

struct Params {
    float width_m = 300.0f;          // anchura de cauce lleno W
    // 1/α = D/(2·Cf): distancia a la que se olvida la curvatura aguas arriba
    // (D calado, Cf coeficiente de fricción). Del orden de 1-2 anchuras.
    float decay_length_m = 450.0f;
    float omega = -1.0f;             // peso de la curvatura local (Howard-Knutson)
    float gamma = 2.5f;              // peso de la curvatura aguas arriba
    // Tasa de migración (m/año) por unidad de curvatura adimensional W·C con
    // la erodibilidad de orilla de referencia.
    float migration_m_yr = 60.0f;
    float node_spacing_m = 100.0f;
    // Corta de cuello cuando dos puntos del eje separados por más de
    // `cutoff_min_arc_m` de cauce quedan a menos de esta distancia.
    float cutoff_distance_m = 360.0f;
    float cutoff_min_arc_m = 1500.0f;
    float dt_yr = 0.5f;
    int fixed_end_nodes = 3;         // nodos fijos en cada extremo
};

// Meandro abandonado por una corta: su eje (extremos en el cauce nuevo) y
// el instante de la corta.
struct Cutoff {
    std::vector<glm::vec2> loop;
    float time_yr = 0.0f;
};

struct Channel {
    std::vector<glm::vec2> axis;
    float time_yr = 0.0f;
};

// Erodibilidad relativa de la orilla que se erosiona (1 = llanura de
// referencia) dado el nodo y la normal hacia la que migra.
using BankErodibility = std::function<float(glm::vec2 node, glm::vec2 outward)>;
// Migración lateral añadida (m/año, positiva a la derecha) que no depende de
// la curvatura: desprendimientos de orilla, troncos y barras que desvían el
// flujo. Sin ella un tramo recto lo sigue siendo (la tasa es ∝ curvatura) y,
// como la inestabilidad solo crece aguas abajo, la cabecera del modelo
// quedaría recta para siempre.
using BankDisturbance = std::function<float(glm::vec2 node, float time_yr)>;

// Curvatura con signo (1/m, positiva en giro a la izquierda) por nodo; nula en
// los extremos.
[[nodiscard]] std::vector<float> curvature(const std::vector<glm::vec2>& axis);

// Tasa adimensional de Howard-Knutson por nodo: Ω·W·C + Γ·(media de W·C aguas
// arriba con peso exp(−s/L)). Positiva = hacia la derecha del sentido de flujo.
[[nodiscard]] std::vector<float> migration_rate(const std::vector<glm::vec2>& axis,
                                                const Params& p);

// Remuestrea el eje a espaciado uniforme (Catmull-Rom entre nodos).
void resample(std::vector<glm::vec2>& axis, float spacing_m);

// Aplica todas las cortas de cuello presentes y devuelve los meandros cortados.
[[nodiscard]] std::vector<Cutoff> neck_cutoffs(std::vector<glm::vec2>& axis, const Params& p,
                                               float time_yr);

// Un paso de dt: migración, remuestreo y cortas.
std::vector<Cutoff> step(Channel& channel, const Params& p, const BankErodibility& erodibility,
                         const BankDisturbance& disturbance = {});

[[nodiscard]] float arc_length(const std::vector<glm::vec2>& axis);
// Longitud del eje / distancia entre sus extremos.
[[nodiscard]] float sinuosity(const std::vector<glm::vec2>& axis);

} // namespace terrain::meander
