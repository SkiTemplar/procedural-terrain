#pragma once

#include <glm/glm.hpp>

#include <array>

namespace render {

// Amplía la caja [lo, hi] con la región donde puede caer su sombra: la caja
// barrida en sentido contrario al sol (`sun_dir`, unitario y hacia el sol)
// hasta la cota `floor_y` (el suelo más bajo que puede recibirla). Con el sol
// muy bajo se limita la pendiente para que la caja no crezca sin fin.
inline void sweep_shadow(glm::vec3& lo, glm::vec3& hi, const glm::vec3& sun_dir, float floor_y) {
    constexpr float kMinSunY = 0.05f;
    const float len = glm::max(hi.y - floor_y, 0.0f) / glm::max(sun_dir.y, kMinSunY);
    const glm::vec3 off = -sun_dir * len;
    lo = glm::min(lo, lo + off);
    hi = glm::max(hi, hi + off);
}

// Frustum de una matriz view_proj (Gribb-Hartmann): los 6 planos salen de
// sumar/restar filas. Sirve igual para la perspectiva de la cámara que para
// la ortográfica del sol (cascadas de sombra). Sin dependencias de OpenGL.
class Frustum {
public:
    explicit Frustum(const glm::mat4& view_proj) : planes_(planes_of(view_proj)) {}

    // Copia para recortar lanzadores de sombra de una cascada: además de
    // cortar este volumen, la sombra de la caja (barrida con sweep_shadow)
    // tiene que caer en `receivers`, el tramo del frustum de la cámara cuyos
    // píxeles leen la cascada. Lo que no sombrea nada visible no se dibuja.
    Frustum with_shadow_receivers(const Frustum& receivers, const glm::vec3& sun_dir,
                                  float floor_y) const {
        Frustum f = *this;
        f.has_receivers_ = true;
        f.receivers_ = receivers.planes_;
        f.sun_dir_ = sun_dir;
        f.floor_y_ = floor_y;
        return f;
    }

    // Como intersects(), pero con el suelo de la sombra de esta caja en
    // `floor_y` en vez del común: el suelo más bajo que de verdad puede
    // alcanzar su sombra, que en terreno llano está metros por debajo y no
    // en el fondo marino.
    bool intersects_caster(const glm::vec3& aabb_min, const glm::vec3& aabb_max,
                           float floor_y) const {
        if (!inside(planes_, aabb_min, aabb_max)) {
            return false;
        }
        if (!has_receivers_) {
            return true;
        }
        glm::vec3 lo = aabb_min;
        glm::vec3 hi = aabb_max;
        sweep_shadow(lo, hi, sun_dir_, glm::max(floor_y, floor_y_));
        return inside(receivers_, lo, hi);
    }

    // Test del vértice positivo: el AABB queda fuera si su esquina más
    // adentrada respecto a algún plano sigue en el semiespacio exterior.
    // Conservador (puede aceptar cajas fuera junto a una arista), nunca
    // descarta una caja que corta el volumen.
    bool intersects(const glm::vec3& aabb_min, const glm::vec3& aabb_max) const {
        if (!inside(planes_, aabb_min, aabb_max)) {
            return false;
        }
        if (!has_receivers_) {
            return true;
        }
        glm::vec3 lo = aabb_min;
        glm::vec3 hi = aabb_max;
        sweep_shadow(lo, hi, sun_dir_, floor_y_);
        return inside(receivers_, lo, hi);
    }

private:
    using Planes = std::array<glm::vec4, 6>;

    static Planes planes_of(const glm::mat4& view_proj) {
        const glm::mat4 m = glm::transpose(view_proj); // filas de view_proj
        return {m[3] + m[0],  // izquierda
                m[3] - m[0],  // derecha
                m[3] + m[1],  // abajo
                m[3] - m[1],  // arriba
                m[3] + m[2],  // cerca
                m[3] - m[2]}; // lejos
    }

    static bool inside(const Planes& planes, const glm::vec3& lo, const glm::vec3& hi) {
        for (const glm::vec4& p : planes) {
            const glm::vec3 positive{p.x >= 0.0f ? hi.x : lo.x, p.y >= 0.0f ? hi.y : lo.y,
                                     p.z >= 0.0f ? hi.z : lo.z};
            if (glm::dot(glm::vec3{p}, positive) + p.w < 0.0f) {
                return false;
            }
        }
        return true;
    }

    Planes planes_{};
    bool has_receivers_ = false;
    Planes receivers_{};
    glm::vec3 sun_dir_{0.0f, 1.0f, 0.0f};
    float floor_y_ = 0.0f;
};

} // namespace render
