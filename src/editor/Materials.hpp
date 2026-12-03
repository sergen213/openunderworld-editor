// Material browser (docs/materials.md): the uploaded scene's materials (scene::SceneData::materials, SubMesh::
// materialId), their textures as UI images (Renderer::uiTexture), and their shaders: the D3D9 SM3 programs and the GLSL
// the engine translates them to (render::sm3::translate, the same call the backends make), compiled to SPIR-V for the
// GL and Vulkan flavours to show diagnostics.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ou::editor {

struct EditorContext;

struct ShaderInfo {
    bool present = false;     // the scene carries the program's bytecode
    bool translated = false;  // sm3::translate produced GLSL
    std::string error;        // why not (parse / translate)
    std::string glsl;         // the translation (the running renderer's flavour)
    std::string disassembly;  // the D3D9 program
    std::optional<std::string> validation; // after validate: "" = both flavours compile, else the diagnostics
};

struct MaterialsState {
    std::map<std::pair<uint64_t, bool>, ShaderInfo> shaders; // (hash, colorFromVertex) -> translation (hashes are stable)
    // Vulkan UI images (ImGui descriptor sets) by texture id, for this renderer and scene upload
    std::map<uint32_t, void*> images;
    std::vector<std::pair<int, void*>> retired; // freed once the frames that drew them are done (ImGui frame count)
    std::string imagesRenderer;
    uint64_t imagesScene = 0;
    int selected = -1; // index in SceneData::materials
    char filter[64] = {};
};

struct MaterialRow {
    size_t index = 0;          // in SceneData::materials
    size_t uses = 0, doubleSided = 0; // sub-meshes drawing with it, of them double-sided
};
std::vector<MaterialRow> sceneMaterials(EditorContext& ctx);
// The translation of program `hash` (0 = the generic path) for a material (skinParams: COLOR0 from the vertex).
const ShaderInfo& shaderInfo(EditorContext& ctx, uint64_t hash, bool colorFromVertex);
// Compiles the translation for OpenGL 4.5 and Vulkan 1.3 (libshaderc): "" = both compile, else the errors.
std::string validateShader(EditorContext& ctx, uint64_t hash, bool colorFromVertex);
// A scene texture as an ImGui texture id (0 = none: not uploaded, a cube map, or no UI backend); `why` says which.
uint64_t materialImage(EditorContext& ctx, uint32_t textureId, std::string* why = nullptr);
void retireMaterialImages(EditorContext& ctx); // per UI frame: frees descriptor sets no frame uses any more

} // namespace ou::editor
