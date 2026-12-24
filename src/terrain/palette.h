#pragma once

#include "terrain/generator.h"

#include <glm/glm.hpp>

#include <cstdint>

namespace terrain {

// Color base por material, sin gradientes ni variación.
glm::vec3 material_color(Material m);

// Color de la brizna de césped donde el bioma es árido.
struct DryHerb {
    glm::vec3 tint{1.0f}; // cociente frente al verde de la pradera atlántica
    float weight = 0.0f;  // [0, 1] parte del color que decide la aridez
};
// 0 en los biomas de suelo cerrado (isla, fiordos, tundra): su césped no
// cambia. En los demás, la hierba del bioma, agostada por el déficit local.
DryHerb dry_herb(const GroundLook& look, float deficit) noexcept;

// Fracción de suelo tapada por una lámina de arena de `thickness_m`: la mitad a
// 25 cm, el espesor desde el que la clasificación llama arena a la celda.
[[nodiscard]] constexpr float sand_sheet_cover(float thickness_m) noexcept {
    constexpr float kHalfCoverM = 0.25f;
    return thickness_m > 0.0f ? thickness_m / (thickness_m + kHalfCoverM) : 0.0f;
}

// Paleta del suelo (C4): color final por material con gradientes anclados a
// los campos del mundo generado — nivel del mar, línea de nieve efectiva,
// cumbre real y litología del LEM — nunca a cotas absolutas (review paleta
// 2026-07-11: las cotas fijas se degradaban al mover seed o sliders).
// Compartida por el terreno chunked y el dump de verificación (--dump-costa):
// lo que ves in-game es lo que verifica el BMP.
class Palette {
public:
    explicit Palette(const TerrainData& data);

    // Color final del suelo, moteado y bandeado incluidos. wx/wz es la
    // posición real del vértice (moteado estable); cx/cz la warpeada con la
    // que se muestreó el material (los campos siguen el borde serpenteante).
    glm::vec3 ground(Material m, float forest_density, float climate, float y,
                     float wx, float wz, float cx, float cz) const;

    // Variación por faceta del estilo low-poly: modula el color base de
    // ground() con lo que distingue a dos caras vecinas — pendiente y
    // orientación al sol de la propia cara (solana seca y cálida, umbría
    // fresca), lluvia local y un pequeño salto de valor por cara (`id`).
    // n = normal de la cara; cx/cz = centroide warpeado.
    // y = cota del centroide (nieve retenida en caras altas tendidas).
    // facet_m = arista horizontal de la cara: el relieve que decide el color
    // se mide a esa escala si supera la fija (0 = escala fija).
    glm::vec3 face(glm::vec3 base, Material m, glm::vec3 n, float y, float cx, float cz,
                   std::uint32_t id, float facet_m = 0.0f) const;

    // El suelo de un nodo separado en capas: el color de lo que hay debajo y
    // las coberturas continuas de lo que lo tapa. El contacto (nieve o roca,
    // arena o grava, una capa u otra) lo decide el fragment en cada píxel; con
    // el color ya compuesto en el nodo, el contacto seguía los triángulos en
    // dientes de sierra.
    struct Layers {
        glm::vec3 base{0.0f};
        float snow = 0.0f;   // [0, 1]; el contacto cae en 0.5
        float sand = 0.0f;   // [0, 1], solo en mundos con arena propia (erg)
        float strata = 0.0f; // parte del color base que es roca estratificada
    };
    Layers layers(Material m, float forest_density, float climate, glm::vec3 n,
                  const glm::vec3& p, float cx, float cz, std::uint32_t id,
                  float facet_m) const;

    // Cobertura de nieve que layers() pinta en ese nodo, sin calcular el color.
    // La siembra de vegetación la consulta (veg/snow_mask.h): el material de la
    // celda no basta, porque la nieve también cubre hierba, bosque y roca.
    float snow_on(Material m, glm::vec3 n, float y, float cx, float cz, float facet_m) const;

    DryHerb dry_herb_at(float wx, float wz) const;

    // Datos de las capas que el fragment pinta (los mismos que usa ground()).
    float snow_line() const { return snow_line_; }
    float snow_span() const { return snow_span_; }
    bool has_snow() const { return has_snow_; }
    // Cota bajo la que solo queda la nieve de las celdas de Material::Snow.
    float snow_floor() const;
    glm::vec3 world_sand() const { return world_sand_; }
    bool has_world_sand() const { return world_sand_.r + world_sand_.g + world_sand_.b > 0.0f; }

private:
    const TerrainData* data_;
    bool has_snow_ = false; // el mundo puede tener nieve en el suelo
    bool barren_ = false; // mundo sin vida: paleta de regolito (regolith_palette.h)
    float sea_level_ = 0.0f;
    float snow_line_ = 0.0f; // nieve estacional de referencia
    float tree_line_ = 1.0f;
    glm::vec3 sun_{0.0f, 1.0f, 0.0f}; // hacia el sol fijo del mundo
    float snow_span_ = 1.0f; // recorrido nieve sucia → blanca pura
    float rock_low_ = 0.0f;  // arranque del gradiente de roca (sobre el mar)
    float rock_span_ = 1.0f;
    bool crystalline_ = false; // zócalo de gneis: sin estratos sedimentarios
    glm::vec3 scree_fresh_{0.66f, 0.64f, 0.60f}; // fractura fresca del canchal
    bool volcanic_ = false;  // el mundo trae edad de superficie (roca volcánica)
    glm::vec3 world_sand_{0.0f}; // arena seca de la receta ({0} = de playa)
    float heath_climate_ = 0.0f; // [0, 1] oceanidad: la landa atlántica pide inviernos suaves
    float herb_succession_frac_ = 1.0f; // etapa herbácea sobre aluvión reciente
    bool alluvial_ = false;             // llanura aluvial (ríos en equilibrio)

    // Bilineal de un campo cuadrado res² que cubre el mapa (fallback si falta).
    float field_at(const std::vector<float>& field, int res, float wx, float wz,
                   float fallback) const;
    float lithology_at(float wx, float wz) const;    // bilineal, grid macro
    float surface_age_at(float wx, float wz) const;  // años; antigua si no hay campo
    glm::vec3 volcanic_rock(float cx, float cz) const;
    float dryness_at(float wx, float wz) const;      // déficit hídrico [0,1]
    float water_level_near(float wx, float wz) const; // NaN si no hay agua
    bool littoral_near(float wx, float wz) const;     // banda de oleaje
    float fresh_water_fraction(float wx, float wz) const; // lámina dulce cerca [0,1]
    float wet_fringe(float y, float wx, float wz) const;  // franja mojada de ribera [0,1]
    glm::vec3 rock_base(float y, float climate, float cx, float cz) const;
    glm::vec3 rock(float y, float climate, float wx, float wz,
                   float cx, float cz) const;
    glm::vec3 scree(float y, float climate, float cx, float cz) const;
    glm::vec3 snow(float y) const;
    glm::vec3 beach_sand(float y, float climate) const;
    // Relieve a escala fija (~12 m) o a la de la faceta si es mayor.
    struct Relief {
        float tan_slope = 0.0f;  // tanβ a ~12 m
        float concavity = 0.0f;  // > 0 canal o vaguada, < 0 cresta (anillo de 30 m)
        float sunny = 0.0f;      // insolación de la ladera a ~12 m, [-1, 1]
    };
    // Lo que una cara aporta a su color además del material.
    struct FaceCtx {
        float slope = 0.0f;  // 1 − n.y de la cara
        float sunny = 0.0f;  // insolación relativa a un llano, [-1, 1]
        float y = 0.0f;
        float cx = 0.0f;
        float cz = 0.0f;
        std::uint32_t id = 0;
        bool mountain = false; // se midió el relieve
        Relief relief;
    };
    Relief relief_at(float wx, float wz, float facet_m) const;
    float sunny_of(glm::vec3 n) const; // insolación relativa a un llano, [-1, 1]
    // Cobertura k en [0, 1] → decisión casi binaria por cara (ver palette.cpp).
    float pick(float k, const FaceCtx& f, std::uint32_t salt) const;
    float snow_cover(const FaceCtx& f) const;
    float snow_anchor() const; // cota de referencia de los neveros
    float snow_layer(Material m, const FaceCtx& f, float facet_m) const;
    // Fracción de purga de nieve por pendiente; el límite sube con la cota.
    float snow_shed(float y, float tan_slope) const;
    glm::vec3 alpine_turf(float y, float sunny) const;
    glm::vec3 mountain_rock(glm::vec3 c, const FaceCtx& f) const;
    glm::vec3 rock_weathering(glm::vec3 c, const FaceCtx& f) const;
    glm::vec3 grass_outcrop(glm::vec3 c, Material m, const FaceCtx& f) const;
    // Suelo de hierba y de roca sin la nieve que retienen (la añade face()).
    glm::vec3 grass_face(glm::vec3 c, Material m, const FaceCtx& f) const;
    glm::vec3 rock_face(glm::vec3 c, Material m, const FaceCtx& f) const;
    glm::vec3 snow_face(glm::vec3 c, const FaceCtx& f) const;
    // Lecho de agua dulce: en una garganta empinada es roca lavada, no limo.
    float bed_rock_cover(Material m, const FaceCtx& f) const;
    glm::vec3 bed_face(glm::vec3 c, Material m, const FaceCtx& f, float wx, float wz) const;
    float fresh_depth_shade(float y, float wx, float wz) const; // oscurecido por calado
    FaceCtx face_ctx(Material m, glm::vec3 n, float y, float cx, float cz,
                     std::uint32_t id, float facet_m) const;
    float snow_bare(const FaceCtx& f) const;   // purga y barrido del viento [0,1]
    glm::vec3 snow_wall(const FaceCtx& f) const; // roca que asoma en una calva
    float outcrop_cover(Material m, const FaceCtx& f) const;
    float strata_share(Material m, float forest_density, const FaceCtx& f) const;
    // Fracción de celdas de material `m` alrededor de un punto (núcleo de
    // tienda de 2.5 pasos): continua, sin el salto de la celda más próxima.
    template <class Value>
    float node_average(float wx, float wz, float step_m, Value value) const;
    float material_cover(Material m, float wx, float wz, float step_m) const;
    float sand_cover(float wx, float wz, float step_m) const;
    glm::vec3 face_variation(glm::vec3 c, Material m, float cx, float cz,
                             std::uint32_t id) const;
};

} // namespace terrain
