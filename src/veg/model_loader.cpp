#include "veg/model_loader.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>

namespace veg {
namespace {

using json = nlohmann::json;

constexpr std::uint32_t kGlbMagic = 0x46546C67;  // "glTF"
constexpr std::uint32_t kChunkJson = 0x4E4F534A; // "JSON"
constexpr std::uint32_t kChunkBin = 0x004E4942;  // "BIN\0"

constexpr int kFloat = 5126;
constexpr int kUByte = 5121;
constexpr int kUShort = 5123;
constexpr int kUInt = 5125;

std::uint32_t read_u32(const std::uint8_t* p) {
    std::uint32_t v = 0;
    std::memcpy(&v, p, sizeof(v)); // glTF es little-endian, como el destino
    return v;
}

int component_size(int type) {
    switch (type) {
    case kFloat: case kUInt: return 4;
    case kUShort: return 2;
    case kUByte: return 1;
    default: return 0;
    }
}

int component_count(const std::string& type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    return 0;
}

// Accesor ya validado contra su vista y el trozo BIN: puntero al primer
// elemento, separación entre elementos y forma.
struct AccessorView {
    const std::uint8_t* data = nullptr;
    std::size_t stride = 0;
    std::size_t count = 0;
    int comps = 0;
    int comp_type = 0;
    bool normalized = false;
};

// Valor de un componente como float; los enteros normalizados se escalan a [0,1].
float component_value(const AccessorView& a, std::size_t i, int c) {
    const std::uint8_t* p = a.data + i * a.stride + static_cast<std::size_t>(c * component_size(a.comp_type));
    switch (a.comp_type) {
    case kFloat: {
        float v = 0.0f;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    case kUShort: {
        std::uint16_t v = 0;
        std::memcpy(&v, p, sizeof(v));
        return a.normalized ? static_cast<float>(v) / 65535.0f : static_cast<float>(v);
    }
    case kUByte: return a.normalized ? static_cast<float>(*p) / 255.0f : static_cast<float>(*p);
    default: return 0.0f;
    }
}

std::uint32_t index_value(const AccessorView& a, std::size_t i) {
    const std::uint8_t* p = a.data + i * a.stride;
    switch (a.comp_type) {
    case kUInt: return read_u32(p);
    case kUShort: {
        std::uint16_t v = 0;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    default: return *p;
    }
}

struct GlbDoc {
    json doc;
    const std::uint8_t* bin = nullptr;
    std::size_t bin_size = 0;
};

// Localiza un accesor y comprueba que sus datos caben en el trozo BIN.
bool resolve_accessor(const GlbDoc& g, int index, AccessorView& out, std::string& err) {
    const auto& accessors = g.doc.value("accessors", json::array());
    if (index < 0 || static_cast<std::size_t>(index) >= accessors.size()) {
        err = "accesor " + std::to_string(index) + " inexistente";
        return false;
    }
    const json& acc = accessors[static_cast<std::size_t>(index)];
    if (acc.contains("sparse")) {
        err = "accesor " + std::to_string(index) + ": los accesores dispersos no están soportados";
        return false;
    }
    out.comp_type = acc.value("componentType", 0);
    out.comps = component_count(acc.value("type", ""));
    out.count = acc.value("count", std::size_t{0});
    out.normalized = acc.value("normalized", false);
    const int csize = component_size(out.comp_type);
    if (csize == 0 || out.comps == 0 || !acc.contains("bufferView")) {
        err = "accesor " + std::to_string(index) + ": tipo de componente o vista no soportados";
        return false;
    }
    const auto& views = g.doc.value("bufferViews", json::array());
    const std::size_t vi = acc["bufferView"].get<std::size_t>();
    if (vi >= views.size()) {
        err = "accesor " + std::to_string(index) + ": bufferView inexistente";
        return false;
    }
    const json& view = views[vi];
    if (view.value("buffer", 0) != 0) {
        err = "solo se admite el buffer 0 (el trozo BIN del GLB)";
        return false;
    }
    const std::size_t elem = static_cast<std::size_t>(csize * out.comps);
    out.stride = view.value("byteStride", std::size_t{0});
    if (out.stride == 0) out.stride = elem;
    const std::size_t view_start = view.value("byteOffset", std::size_t{0});
    const std::size_t view_size = view.value("byteLength", std::size_t{0});
    const std::size_t offset = acc.value("byteOffset", std::size_t{0});
    // Validate with subtraction/division before adding offsets or multiplying
    // counts: malformed JSON can otherwise wrap size_t and bypass the bounds.
    if (view_start > g.bin_size || view_size > g.bin_size - view_start ||
        offset > view_size || out.stride < elem || out.count == 0 ||
        elem > view_size - offset ||
        out.count - 1 > (view_size - offset - elem) / out.stride) {
        err = "accesor " + std::to_string(index) + ": datos fuera del trozo BIN";
        return false;
    }
    out.data = g.bin + view_start + offset;
    return true;
}

bool node_has_transform(const json& node) {
    return node.contains("matrix") || node.contains("translation") || node.contains("rotation") ||
           node.contains("scale");
}

bool read_primitive(const GlbDoc& g, const json& prim, const std::string& name, ModelData& out,
                    std::string& err) {
    if (prim.value("mode", 4) != 4) {
        err = name + ": solo se admiten triángulos (mode 4)";
        return false;
    }
    const json& attrs = prim.value("attributes", json::object());
    for (const char* required : {"POSITION", "NORMAL", "COLOR_0"}) {
        if (!attrs.contains(required)) {
            err = name + ": falta el atributo " + required;
            return false;
        }
    }
    if (!prim.contains("indices")) {
        err = name + ": malla sin índices";
        return false;
    }
    AccessorView pos, nor, col, idx;
    if (!resolve_accessor(g, attrs["POSITION"].get<int>(), pos, err) ||
        !resolve_accessor(g, attrs["NORMAL"].get<int>(), nor, err) ||
        !resolve_accessor(g, attrs["COLOR_0"].get<int>(), col, err) ||
        !resolve_accessor(g, prim["indices"].get<int>(), idx, err)) {
        err = name + ": " + err;
        return false;
    }
    if (pos.comp_type != kFloat || pos.comps != 3 || nor.comp_type != kFloat || nor.comps != 3 ||
        col.comps < 3 || idx.comps != 1 || idx.comp_type == kFloat) {
        err = name + ": formato de atributos no soportado";
        return false;
    }
    if (nor.count != pos.count || col.count != pos.count || pos.count == 0 || idx.count % 3 != 0 ||
        idx.count == 0) {
        err = name + ": recuentos de atributos incoherentes";
        return false;
    }
    out.vertices.resize(pos.count);
    for (std::size_t i = 0; i < pos.count; ++i) {
        render::Vertex& v = out.vertices[i];
        v.position = {component_value(pos, i, 0), component_value(pos, i, 1), component_value(pos, i, 2)};
        v.normal = {component_value(nor, i, 0), component_value(nor, i, 1), component_value(nor, i, 2)};
        v.color = {component_value(col, i, 0), component_value(col, i, 1), component_value(col, i, 2)};
    }
    out.indices.resize(idx.count);
    for (std::size_t i = 0; i < idx.count; ++i) {
        const std::uint32_t k = index_value(idx, i);
        if (k >= pos.count) {
            err = name + ": índice " + std::to_string(k) + " fuera de rango";
            return false;
        }
        out.indices[i] = k;
    }
    return true;
}

// Separa la cabecera y los trozos JSON y BIN del contenedor.
bool split_chunks(const std::vector<std::uint8_t>& bytes, GlbDoc& g, std::string& err) {
    if (bytes.size() < 20 || read_u32(bytes.data()) != kGlbMagic) {
        err = "no es un GLB (cabecera inválida)";
        return false;
    }
    if (read_u32(bytes.data() + 4) != 2) {
        err = "versión de glTF no soportada (solo 2)";
        return false;
    }
    const std::size_t total = std::min<std::size_t>(read_u32(bytes.data() + 8), bytes.size());
    std::size_t pos = 12;
    bool have_json = false;
    while (pos + 8 <= total) {
        const std::size_t len = read_u32(bytes.data() + pos);
        const std::uint32_t type = read_u32(bytes.data() + pos + 4);
        pos += 8;
        if (len > total - pos) {
            err = "GLB truncado: un trozo excede el tamaño del fichero";
            return false;
        }
        if (type == kChunkJson && !have_json) {
            g.doc = json::parse(bytes.begin() + static_cast<std::ptrdiff_t>(pos),
                                bytes.begin() + static_cast<std::ptrdiff_t>(pos + len), nullptr, false);
            if (g.doc.is_discarded()) {
                err = "el JSON del GLB es inválido";
                return false;
            }
            have_json = true;
        } else if (type == kChunkBin && g.bin == nullptr) {
            g.bin = bytes.data() + pos;
            g.bin_size = len;
        }
        pos += (len + 3) & ~std::size_t{3};
    }
    if (!have_json || g.bin == nullptr) {
        err = "el GLB no contiene los trozos JSON y BIN";
        return false;
    }
    return true;
}

} // namespace

TopView top_view(const ModelData& m) {
    TopView tv;
    glm::vec3 weighted{0.0f};
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const render::Vertex& a = m.vertices[m.indices[i]];
        const render::Vertex& b = m.vertices[m.indices[i + 1]];
        const render::Vertex& c = m.vertices[m.indices[i + 2]];
        // Mitad de la componente y del producto vectorial = área en planta.
        const float up = 0.5f * glm::cross(b.position - a.position, c.position - a.position).y;
        if (up > 0.0f) {
            tv.area += up;
            weighted += up * c.color; // color del vértice provocador (flat)
        }
    }
    if (tv.area > 0.0f) {
        tv.color = weighted / tv.area;
    }
    return tv;
}

void match_lod_appearance(std::vector<ModelData>& lods) {
    if (lods.size() < 2) {
        return;
    }
    const TopView base = top_view(lods.front());
    if (base.area <= 0.0f) {
        return;
    }
    for (std::size_t l = 1; l < lods.size(); ++l) {
        const TopView tv = top_view(lods[l]);
        if (tv.area <= 0.0f) {
            continue;
        }
        const float s = std::clamp(std::sqrt(base.area / tv.area), 1.0f / 1.3f, 1.3f);
        glm::vec3 tint{1.0f};
        for (int ch = 0; ch < 3; ++ch) {
            if (tv.color[ch] > 0.0f) {
                tint[ch] = std::clamp(base.color[ch] / tv.color[ch], 0.7f, 1.4f);
            }
        }
        for (render::Vertex& v : lods[l].vertices) {
            v.position.x *= s;
            v.position.z *= s;
            v.color = glm::min(v.color * tint, glm::vec3{1.0f});
        }
    }
}

std::string model_name(std::string_view species, int variant, int lod) {
    return std::string(species) + "_v" + std::to_string(variant) + "_lod" + std::to_string(lod);
}

std::filesystem::path species_model_path(const std::filesystem::path& dir, std::string_view species) {
    return dir / (std::string(species) + ".glb");
}

ModelFileResult parse_glb(const std::vector<std::uint8_t>& bytes) try {
    ModelFileResult res;
    GlbDoc g;
    if (!split_chunks(bytes, g, res.error)) return res;
    const auto& nodes = g.doc.value("nodes", json::array());
    const auto& meshes = g.doc.value("meshes", json::array());
    for (const json& node : nodes) {
        if (!node.contains("mesh")) continue;
        const std::string name = node.value("name", "");
        if (node_has_transform(node)) {
            res.error = name + ": los nodos con transformación no están soportados";
            res.meshes.clear();
            return res;
        }
        const std::size_t mi = node["mesh"].get<std::size_t>();
        if (mi >= meshes.size() || meshes[mi].value("primitives", json::array()).size() != 1) {
            res.error = name + ": se espera una malla con una única primitiva";
            res.meshes.clear();
            return res;
        }
        NamedModel nm;
        nm.name = name;
        if (!read_primitive(g, meshes[mi]["primitives"][0], name, nm.data, res.error)) {
            res.meshes.clear();
            return res;
        }
        res.meshes.push_back(std::move(nm));
    }
    if (res.meshes.empty()) res.error = "el GLB no contiene ninguna malla";
    return res;
} catch (const json::exception& e) {
    ModelFileResult res;
    res.error = std::string("esquema GLB invalido: ") + e.what();
    return res;
}

std::optional<std::filesystem::path> find_models_directory(std::filesystem::path start) {
    std::error_code ec;
    start = std::filesystem::absolute(start, ec);
    if (ec) return std::nullopt;
    if (std::filesystem::is_regular_file(start, ec)) start = start.parent_path();
    for (auto current = start; !current.empty();) {
        const auto candidate = current / "assets" / "models";
        if (std::filesystem::is_directory(candidate, ec)) return candidate;
        const auto parent = current.parent_path();
        if (parent == current) break;
        current = parent;
    }
    return std::nullopt;
}

ModelFileResult load_glb_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        ModelFileResult res;
        res.error = "no se puede abrir " + path.string();
        return res;
    }
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    ModelFileResult res = parse_glb(bytes);
    if (!res.ok()) res.error = path.string() + ": " + res.error;
    return res;
}

ModelLoadResult load_species_model(const std::filesystem::path& dir, std::string_view species,
                                   int variant, int lod) {
    ModelLoadResult out;
    if (variant < 0 || variant >= kModelVariants || lod < 0 || lod >= kMaxModelLods) {
        out.error = "variante o LOD fuera de rango: " + model_name(species, variant, lod);
        return out;
    }
    ModelFileResult file = load_glb_file(species_model_path(dir, species));
    if (!file.ok()) {
        out.error = file.error;
        return out;
    }
    const std::string wanted = model_name(species, variant, lod);
    for (NamedModel& m : file.meshes) {
        if (m.name == wanted) {
            out.model = std::move(m.data);
            return out;
        }
    }
    out.error = species_model_path(dir, species).string() + ": no contiene la malla " + wanted;
    return out;
}

} // namespace veg
