#pragma once

#include <glm/vec3.hpp>

#include <cstddef>
#include <vector>

namespace terrain {

class Heightfield;

// Capa de una serie sedimentaria horizontal.
struct Stratum {
    float thickness_m = 0.0f;
    // Litología del LEM (0 = roca dura … 1 = blanda): erodibilidad, área
    // crítica de canalización, deposición y difusión de ladera.
    float lith = 0.5f;
    // Pendiente crítica de la masa rocosa relativa a TerrainConfig::talus_slope
    // (Selby): una arenisca masiva sostiene paredes casi verticales; una lutita
    // se desmorona hasta su talud.
    float strength = 1.0f;
    glm::vec3 color{0.6f, 0.5f, 0.4f}; // color de la roca fresca de la capa
    // Bancos de la capa: espesor medio (m; 0 = masiva, sin bancos a la vista) y
    // contraste de valor entre uno y otro.
    float bed_m = 0.0f;
    float bed_contrast = 0.0f;
};

// Serie estratificada: la formación depende de la cota de la ROCA, no de la
// posición en planta. Las superficies de estrato son horizontales salvo el
// buzamiento y los pliegues suaves que recoge `top_m`, y se mueven con la
// roca cuando el uplift la levanta.
struct Stratigraphy {
    std::vector<Stratum> layers; // de techo a muro; la última se prolonga
    // Cota del techo de la serie por celda (grid res², en el marco de quien la
    // use: el LEM al principio de la simulación, el mundo tras ella).
    std::vector<float> top_m;
    int res = 0;

    [[nodiscard]] bool empty() const noexcept { return layers.empty(); }
    // Capa a una profundidad bajo el techo (la primera sobre el techo, la
    // última bajo el muro).
    [[nodiscard]] std::size_t layer_at_depth(float depth_m) const noexcept;
    [[nodiscard]] const Stratum& at(float elevation_m, std::size_t cell) const noexcept {
        return layers[layer_at_depth(top_m[cell] - elevation_m)];
    }
    // Techo bilineal en coordenadas de mundo de un dominio de lado size_m
    // centrado en el origen.
    [[nodiscard]] float top_at(float wx, float wz, float size_m) const noexcept;
};

// Formación aflorante en cada celda del heightfield (litología y resistencia),
// evaluada en la cota final de la propia celda.
struct OutcropFields {
    std::vector<float> lith;
    std::vector<float> strength;
};
[[nodiscard]] OutcropFields outcrop_fields(const Stratigraphy& strata, const Heightfield& hf);

// Color de la roca a la cota `y` en (wx, wz): el de su capa, con un contacto
// de transición de pocos metros para que la cara de un triángulo no salte de
// color en mitad de una capa.
// (strata_color_at_depth: el mismo color por profundidad bajo el techo; con él
// se hornea la tabla que el fragment lee por píxel.)
[[nodiscard]] glm::vec3 strata_color_at_depth(const Stratigraphy& strata, float depth_m);
// Fracción de cantil masivo [0,1] de la capa a esa profundidad: la pared que
// aguanta casi vertical es la que se cubre de barniz del desierto.
[[nodiscard]] float strata_massive_at_depth(const Stratigraphy& strata, float depth_m);
[[nodiscard]] glm::vec3 strata_color(const Stratigraphy& strata, float y, float wx,
                                     float wz, float size_m);

} // namespace terrain
