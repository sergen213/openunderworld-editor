// Import / export pipeline (docs/content.md "Import and export"). Data layers, none of which touch the game data:
//   original data   the game's bigfiles, read-only (exports read them)
//   assets/         imported sources: a copy of every file an import read, assets/imported/<name>/
//   generated/      derived files, rebuilt from assets/ or the originals: generated/meshes/<name>.oumesh (the engine's
//                   project meshes, formats/ProjectMesh.hpp), generated/textures/<name>.png, generated/export/<name>/
//   levels/         the unit overrides that place project meshes (Document "meshes")
//   .cache/         thumbnails and other throwaway files
// The registry, assets/registry.json, records for every product its source path, the source's SHA-256, the import
// settings, the files read (copied under assets/), the files made and a history of imports / re-imports / exports.
#pragma once

#include "edit/Gltf.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ou::edit {

class Project;

struct RegistryEntry {
    std::string kind;                      // "model", "texture" or "export"
    std::string source;                    // the imported file (absolute) or, for an export, the original asset id
    std::string sha256;                    // of `source` at the last import (empty for exports)
    nlohmann::json settings = nlohmann::json::object();
    std::vector<std::string> dependencies; // project-relative copies of the files read (assets/imported/...)
    std::vector<std::string> products;     // project-relative files made (generated/...)
    std::vector<nlohmann::json> history;   // {"time" (UTC ISO 8601), "action", "sha256"?, "note"?}
};

class AssetRegistry {
public:
    static constexpr const char* kFile = "assets/registry.json";
    // The project's registry; an empty one when the file does not exist. Throws std::runtime_error when it is malformed.
    static AssetRegistry load(const std::filesystem::path& project);
    void save() const; // atomic (edit::writeAtomic)
    const std::filesystem::path& project() const { return project_; }
    std::map<std::string, RegistryEntry> entries; // by name: the product's project-relative path without extension
private:
    std::filesystem::path project_;
};

std::string sha256File(const std::filesystem::path& p); // lowercase hex; throws std::runtime_error when unreadable
std::string assetName(std::string_view wanted);         // a file-name-safe name ([A-Za-z0-9_.-], others '_')

struct ImportSummary {
    std::string key;  // registry entry
    std::string file; // project-relative product (.oumesh or .png)
    size_t vertices = 0, triangles = 0, submeshes = 0, textures = 0;
    std::vector<std::string> warnings;
};

// .gltf / .glb / .obj -> generated/meshes/<name>.oumesh, the files read copied to assets/imported/<name>/. A name in
// use is replaced (a re-import). Throws std::runtime_error (unreadable or unsupported files, nothing to import).
ImportSummary importModel(AssetRegistry& r, const std::filesystem::path& source, ImportFrame frame = {}, std::string name = {});
// .png / .jpg / .jpeg -> generated/textures/<name>.png (RGBA), the source copied to assets/imported/<name>/.
ImportSummary importTexture(AssetRegistry& r, const std::filesystem::path& source, std::string name = {});
// The source's SHA-256 now when it differs from the registry's (nullopt: unchanged, or the source is gone).
std::optional<std::string> sourceChanged(const AssetRegistry& r, const std::string& key);
// Imports the entry's source again with its settings (its copy under assets/ when the source is gone).
ImportSummary reimport(AssetRegistry& r, const std::string& key);
// Sets submesh `submesh` of model `model` to the texture of texture entry `texture` (both registry keys).
void retexture(AssetRegistry& r, const std::string& model, size_t submesh, const std::string& texture);
// Imported models (registry kind "model") whose mesh no document of `p` places (Document "meshes" "asset"; the
// in-memory documents, unsaved edits included). Registry keys.
std::vector<std::string> unusedModels(const AssetRegistry& r, const Project& p);
// Deletes an entry: its products, its copies under assets/imported/, the entry (registry saved). Not undoable.
void removeEntry(AssetRegistry& r, const std::string& key);

// Exports to generated/export/<name>/ (registry kind "export"): a decoded original model as glTF, a texture as PNG.
ExportResult exportModel(AssetRegistry& r, const scene::SceneData& sc, const std::string& assetId, std::string name = {});
std::filesystem::path exportTexture(AssetRegistry& r, const scene::TextureData& t, const std::string& assetId, size_t mip = 0,
                                    std::string name = {});

} // namespace ou::edit
