// Model and image exchange (docs/content.md "Import and export"): glTF 2.0 export of decoded original models, glTF /
// GLB and Wavefront OBJ import into the engine's project mesh form (formats::ProjectMesh), PNG / JPEG decoding and PNG
// encoding (stb_image, stb_image_write).
//
// Frames: the game is Z-up in game units (physics::kUnitsPerMetre = 280 per metre), glTF is Y-up in metres. Exports keep
// the vertex data as the game has it and put the conversion in the root node's matrix; imports apply every node matrix
// and then ImportFrame (default: Y-up metres to Z-up game units), so an exported model imports back to its own vertices.
#pragma once

#include "formats/ProjectMesh.hpp"
#include "scene/Assets.hpp"

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ou::edit {

inline constexpr float kGameUnitsPerMetre = 280.0f; // physics::kUnitsPerMetre

// ---- images ---------------------------------------------------------------------------------------------------------

// PNG or JPEG (stb_image) as RGBA8 mip 0; nullopt with `why`.
std::optional<scene::TextureData> loadImage(const std::filesystem::path& path, std::string* why = nullptr);
std::optional<scene::TextureData> loadImage(std::span<const uint8_t> bytes, std::string* why = nullptr);
// RGBA8 rows top first as a PNG file. False when it cannot be written.
bool writePng(const std::filesystem::path& path, uint32_t width, uint32_t height, std::span<const uint8_t> rgba);
// A decoded texture's mip (cube maps: face +X) as RGBA8 rows; empty when the mip does not exist.
std::vector<uint8_t> textureRgba(const scene::TextureData& t, size_t mip = 0);

// ---- export ---------------------------------------------------------------------------------------------------------

struct ExportResult {
    std::vector<std::filesystem::path> files; // .gltf first, then .bin, then PNGs
    std::vector<std::string> warnings;        // what was left out and why
    size_t meshes = 0, triangles = 0, textures = 0, joints = 0;
};
// Writes `dir`/`name`.gltf, `name`.bin and `name`_<texture id>.png (base colour of each submesh's texture): every mesh
// of `sc` with its transform, positions, normals, UVs (TEXCOORD_0 / _1), vertex colours, indices per submesh
// (primitives), materials (texture, alpha mode, two-sided), and each skeleton with its skin (joints at the bind pose,
// inverse bind matrices, JOINTS_0 / WEIGHTS_0). Throws std::runtime_error when a file cannot be written.
ExportResult exportGltf(const scene::SceneData& sc, const std::filesystem::path& dir, const std::string& name);

// ---- import ---------------------------------------------------------------------------------------------------------

struct ImportFrame {
    float scale = kGameUnitsPerMetre; // file units -> game units
    bool yUp = true;                  // the file is Y-up (glTF always; most OBJ exporters)
    bool flipV = false;               // v = 1 - v (OBJ: texture origin bottom left; default on for OBJ, see importObj)
};
struct ImportedModel {
    formats::ProjectMesh model;               // one mesh, one submesh per primitive / material; texture ids 1..n
    std::vector<std::filesystem::path> files; // every file read (the source first)
    std::vector<std::string> warnings;
};
// glTF 2.0 (.gltf with external or data: URIs, or .glb): every triangle primitive of the default scene's nodes (all
// root nodes without one), node matrices applied, base-colour texture or factor as the submesh texture, alpha mode,
// double-sided. Missing normals are computed. Skins are imported as their bind pose (static). Throws
// std::runtime_error on malformed or unsupported data (sparse accessors, unsupported URIs).
ImportedModel importGltf(const std::filesystem::path& path, const ImportFrame& frame = {});
// Wavefront OBJ: v / vt / vn / f (polygons fan-triangulated, negative indices), usemtl submeshes, mtllib Kd and map_Kd.
// `frame.flipV` is forced on (OBJ's texture origin is bottom left).
ImportedModel importObj(const std::filesystem::path& path, ImportFrame frame = {});

} // namespace ou::edit
