#include "terrain/unreal_export.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace terrain {

namespace {

// Unreal interpreta el entero de 16 bits como (v − 32768) / 128 cm por unidad
// de escala Z: con escala 100, el recorrido completo son 512 m.
constexpr float kUnrealFullRangeM = 512.0f;
constexpr float kMetersToCm = 100.0f;

struct Layer {
    const char* name;
    std::array<Material, 3> members;
    int count;
};

// Capas de pintura del Landscape: cada material del generador cae en una.
constexpr std::array<Layer, 8> kLayers{{
    {"grass", {Material::Grass}, 1},
    {"forest", {Material::Forest}, 1},
    {"rock", {Material::Rock}, 1},
    {"sand", {Material::Sand, Material::Seabed}, 2},
    {"gravel", {Material::Gravel}, 1},
    {"snow", {Material::Snow}, 1},
    {"riverbed", {Material::RiverBed, Material::LakeBed}, 2},
    {"marsh", {Material::Marsh}, 1},
}};

template <typename T>
bool write_raw(const std::filesystem::path& path, const std::vector<T>& values) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(values.data()),
              static_cast<std::streamsize>(values.size() * sizeof(T)));
    return out.good();
}

// Posición fraccionaria en el grid de origen de la muestra `i` del destino.
float source_coord(int i, int src_res) {
    return static_cast<float>(i) * static_cast<float>(src_res - 1)
         / static_cast<float>(kUnrealLandscapeSize - 1);
}

float bilinear(const std::vector<float>& grid, int res, float fx, float fz) {
    const int x0 = std::clamp(static_cast<int>(fx), 0, res - 2);
    const int z0 = std::clamp(static_cast<int>(fz), 0, res - 2);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);
    const auto at = [&](int x, int z) {
        return grid[static_cast<std::size_t>(z) * static_cast<std::size_t>(res)
                    + static_cast<std::size_t>(x)];
    };
    return std::lerp(std::lerp(at(x0, z0), at(x0 + 1, z0), tx),
                     std::lerp(at(x0, z0 + 1), at(x0 + 1, z0 + 1), tx), tz);
}

std::vector<std::uint16_t> quantize_heights(const TerrainData& data, float min_h,
                                            float span_m) {
    const int n = kUnrealLandscapeSize;
    const int res = data.height.resolution();
    std::vector<std::uint16_t> out(static_cast<std::size_t>(n) * n);
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) {
            const float h = bilinear(data.height.data(), res, source_coord(x, res),
                                     source_coord(z, res));
            const float k = std::clamp((h - min_h) / span_m, 0.0f, 1.0f);
            out[static_cast<std::size_t>(z) * n + x] =
                static_cast<std::uint16_t>(std::lround(k * 65535.0f));
        }
    }
    return out;
}

std::vector<std::uint8_t> layer_mask(const TerrainData& data, const Layer& layer) {
    const int n = kUnrealLandscapeSize;
    const int res = data.height.resolution();
    std::vector<std::uint8_t> out(static_cast<std::size_t>(n) * n);
    for (int z = 0; z < n; ++z) {
        const int sz = static_cast<int>(std::lround(source_coord(z, res)));
        for (int x = 0; x < n; ++x) {
            const int sx = static_cast<int>(std::lround(source_coord(x, res)));
            const Material m = data.material[static_cast<std::size_t>(sz) * res + sx];
            const auto end = layer.members.begin() + layer.count;
            const bool hit = std::find(layer.members.begin(), end, m) != end;
            out[static_cast<std::size_t>(z) * n + x] = hit ? 255 : 0;
        }
    }
    return out;
}

std::string import_notes(const TerrainData& data, float min_h, float span_m) {
    const float xy_scale = data.config.size_m * kMetersToCm
                         / static_cast<float>(kUnrealLandscapeSize - 1);
    const float z_scale = span_m / kUnrealFullRangeM * kMetersToCm;
    // Con el entero 32768 en el origen del actor, la cota 0 del mundo queda a
    // esta altura del actor.
    const float z_location_cm = (min_h + 0.5f * span_m) * kMetersToCm;
    std::ostringstream s;
    s << "Importar en Unreal Engine (modo Landscape > Manage > Import from File)\n"
      << "Heightmap: height.r16 (" << kUnrealLandscapeSize << " x " << kUnrealLandscapeSize
      << ", 16 bits, little-endian)\n"
      << "Scale X = Y = " << xy_scale << "\n"
      << "Scale Z = " << z_scale << "\n"
      << "Location Z = " << z_location_cm << " (cm; deja el nivel del mar en Z = "
      << data.config.sea_level * kMetersToCm << ")\n"
      << "Cota minima = " << min_h << " m, cota maxima = " << min_h + span_m << " m\n"
      << "Capas (8 bits, mismo tamano): ";
    for (const Layer& layer : kLayers) {
        s << "layer_" << layer.name << ".r8 ";
    }
    s << "\nforest_density.r8: densidad de bosque 0-255 para sembrar follaje.\n";
    return s.str();
}

} // namespace

bool export_unreal(const TerrainData& data, const std::string& dir, std::string& error) {
    const std::filesystem::path root(dir);
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (ec) {
        error = "no se pudo crear " + dir + ": " + ec.message();
        return false;
    }
    const auto& h = data.height.data();
    const auto [min_it, max_it] = std::minmax_element(h.begin(), h.end());
    const float min_h = *min_it;
    const float span_m = std::max(*max_it - min_h, 1.0f);

    if (!write_raw(root / "height.r16", quantize_heights(data, min_h, span_m))) {
        error = "no se pudo escribir height.r16";
        return false;
    }
    for (const Layer& layer : kLayers) {
        const std::string name = std::string("layer_") + layer.name + ".r8";
        if (!write_raw(root / name, layer_mask(data, layer))) {
            error = "no se pudo escribir " + name;
            return false;
        }
    }
    const int n = kUnrealLandscapeSize;
    const int res = data.height.resolution();
    std::vector<std::uint8_t> density(static_cast<std::size_t>(n) * n, 0);
    if (data.forest_density.size() == h.size()) {
        for (int z = 0; z < n; ++z) {
            for (int x = 0; x < n; ++x) {
                const float d = bilinear(data.forest_density, res, source_coord(x, res),
                                         source_coord(z, res));
                density[static_cast<std::size_t>(z) * n + x] = static_cast<std::uint8_t>(
                    std::lround(std::clamp(d, 0.0f, 1.0f) * 255.0f));
            }
        }
    }
    if (!write_raw(root / "forest_density.r8", density)) {
        error = "no se pudo escribir forest_density.r8";
        return false;
    }
    std::ofstream notes(root / "LEEME.txt");
    notes << import_notes(data, min_h, span_m);
    if (!notes.good()) {
        error = "no se pudo escribir LEEME.txt";
        return false;
    }
    return true;
}

} // namespace terrain
