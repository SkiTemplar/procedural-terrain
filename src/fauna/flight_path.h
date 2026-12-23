#pragma once

#include <glm/vec3.hpp>

#include <vector>

namespace fauna {

// Ruta cerrada: B-spline cúbica uniforme recorrida por longitud de arco. Es
// C2 (el alabeo no da saltos) y cada tramo queda dentro de la envolvente de
// sus cuatro puntos de control: si todos están por encima de una cota, la
// curva también.
class FlightPath {
public:
    struct Sample {
        glm::vec3 position{0.0f};
        glm::vec3 right{0.0f, 0.0f, 1.0f}; // horizontal, a la derecha del avance
    };

    FlightPath() = default;
    explicit FlightPath(std::vector<glm::vec3> control);

    bool empty() const { return control_.empty(); }
    double length() const { return arc_.empty() ? 0.0 : arc_.back(); }
    // Punto a `s` metros del origen de la ruta (periódico).
    Sample at(double s) const;

private:
    std::vector<glm::vec3> control_;
    std::vector<double> arc_; // longitud acumulada en cada submuestra

    glm::vec3 point(double u) const;
    glm::vec3 tangent(double u) const;
};

} // namespace fauna
