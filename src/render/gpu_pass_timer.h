#pragma once

#include <glad/glad.h>

#include <array>
#include <cstddef>
#include <vector>

namespace render {

// Pases del fotograma cuyo tiempo de GPU se desglosa en el modo --bench.
enum class GpuPass : std::size_t {
    ShadowTerrain = 0,
    ShadowVeg,
    Terrain,
    Veg,
    Grass,
    Water,
    HiZ,
    Fauna,
    Finish,
    Count
};

inline constexpr std::size_t kGpuPassCount = static_cast<std::size_t>(GpuPass::Count);
inline constexpr std::array<const char*, kGpuPassCount> kGpuPassNames = {
    "sombra_terreno", "sombra_veg", "terreno", "veg", "cesped", "agua", "hiz", "fauna",
    "acabado"};

// Desglose del tiempo de GPU por pase con marcas GL_TIMESTAMP (glQueryCounter):
// a diferencia de GL_TIME_ELAPSED, se pueden emitir dentro de la consulta
// GL_TIME_ELAPSED que mide el fotograma entero. Un pase puede abrirse varias
// veces por fotograma (una por cascada); los tramos se suman. Desactivado no
// emite nada y no cuesta nada. La lectura es síncrona: solo para medir.
class GpuPassTimer {
public:
    GpuPassTimer() = default;
    ~GpuPassTimer() {
        if (!queries_.empty()) {
            glDeleteQueries(static_cast<GLsizei>(queries_.size()), queries_.data());
        }
    }
    GpuPassTimer(const GpuPassTimer&) = delete;
    GpuPassTimer& operator=(const GpuPassTimer&) = delete;

    void set_enabled(bool enabled) { enabled_ = enabled; }
    bool enabled() const { return enabled_; }

    void begin_frame() {
        spans_.clear();
        used_ = 0;
    }

    void begin(GpuPass pass) {
        if (!enabled_) {
            return;
        }
        spans_.push_back({pass, stamp(), 0});
    }

    void end() {
        if (!enabled_ || spans_.empty()) {
            return;
        }
        spans_.back().end_query = stamp();
    }

    // Espera a las marcas y devuelve los milisegundos de cada pase.
    std::array<double, kGpuPassCount> resolve() const {
        std::array<double, kGpuPassCount> ms{};
        for (const Span& s : spans_) {
            GLuint64 t0 = 0;
            GLuint64 t1 = 0;
            glGetQueryObjectui64v(queries_[s.begin_query], GL_QUERY_RESULT, &t0);
            glGetQueryObjectui64v(queries_[s.end_query], GL_QUERY_RESULT, &t1);
            ms[static_cast<std::size_t>(s.pass)] += static_cast<double>(t1 - t0) * 1e-6;
        }
        return ms;
    }

private:
    struct Span {
        GpuPass pass;
        std::size_t begin_query;
        std::size_t end_query;
    };

    std::size_t stamp() {
        if (used_ == queries_.size()) {
            queries_.push_back(0);
            glGenQueries(1, &queries_.back());
        }
        glQueryCounter(queries_[used_], GL_TIMESTAMP);
        return used_++;
    }

    bool enabled_ = false;
    std::vector<GLuint> queries_;
    std::vector<Span> spans_;
    std::size_t used_ = 0;
};

} // namespace render
