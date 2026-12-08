#pragma once

#include "veg/models.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace veg {

// Kit de vegetación y rocas hecho en Blender (tools/blender/, ver
// docs/plan-maestro.md): un `.glb` por especie en `assets/models/` con un nodo
// por malla, llamado `<especie>_v<k>_lod<j>`. Cada especie tiene `kModelVariants`
// variantes de forma y `kModelLods` niveles de detalle (LOD0 = máximo detalle).
inline constexpr int kModelVariants = 3;
inline constexpr int kModelLods = 2;
// Niveles que se pueden pedir: los kModelLods obligatorios más un LOD2
// opcional (silueta mínima para la distancia); si falta, se usa el LOD1.
inline constexpr int kMaxModelLods = 3;

// Malla con nombre tal como figura en el nodo del glTF.
struct NamedModel {
    std::string name;
    ModelData data;
};

// Resultado de una carga: o bien `error` vacío y datos válidos, o bien un
// mensaje que dice qué fichero o malla falló y por qué. Nunca se devuelve una
// malla a medias; la reserva a otro modelo es decisión de quien llama.
struct ModelLoadResult {
    ModelData model;
    std::string error;
    bool ok() const { return error.empty(); }
};

struct ModelFileResult {
    std::vector<NamedModel> meshes;
    std::string error;
    bool ok() const { return error.empty(); }
};

// Nombre estable de una malla del kit: "conifer_spruce_v1_lod0".
std::string model_name(std::string_view species, int variant, int lod);

// Ruta del `.glb` de una especie dentro de `dir`: `<dir>/<especie>.glb`.
std::filesystem::path species_model_path(const std::filesystem::path& dir,
                                         std::string_view species);

// Interpreta un GLB en memoria (función pura, sin ficheros). Subconjunto que
// exporta el kit: primitivas de triángulos con POSITION, NORMAL, COLOR_0 e
// índices; nodos sin transformación. Cualquier otra cosa es un error explícito.
ModelFileResult parse_glb(const std::vector<std::uint8_t>& bytes);

// Busca `assets/models` subiendo desde `start` (un directorio o un fichero)
// hasta la raíz del disco, como hace la búsqueda de texturas del terreno.
std::optional<std::filesystem::path> find_models_directory(std::filesystem::path start);

// Lee y interpreta un `.glb` del disco.
ModelFileResult load_glb_file(const std::filesystem::path& path);

// Silueta y color de los LOD simplificados igualados al LOD0 (sin tocar los
// .glb). Al simplificar, el kit encoge la copa: el LOD1 cubre ~77 % del área
// que el LOD0 proyecta desde arriba y entre copas asoma el sotobosque, que se
// lee como un dosel más ralo y oscuro. Cada nivel k >= 1 se escala en
// horizontal por sqrt(A0 / Ak) (A: área proyectada en planta, acotada a
// [1/1.3, 1.3]) y su color por canal por el cociente de colores medios vistos
// desde arriba (acotado a [0.7, 1.4]). La altura no cambia.
void match_lod_appearance(std::vector<ModelData>& lods);

// Área de la malla proyectada en planta (caras que miran arriba) y color
// medio ponderado por esa área.
struct TopView {
    float area = 0.0f;
    glm::vec3 color{0.0f};
};
TopView top_view(const ModelData& m);

// Carga una malla concreta del kit: `<dir>/<species>.glb`, nodo
// `<species>_v<variant>_lod<lod>`. Error explícito si falta el fichero, la
// malla o los índices están fuera de rango.
ModelLoadResult load_species_model(const std::filesystem::path& dir, std::string_view species,
                                   int variant, int lod);

} // namespace veg
