// Import / export in the editor (docs/content.md "Import and export"): the open project's asset registry
// (edit::AssetRegistry) and the actions the Import / Export panel and the editor test share.
#pragma once

#include "edit/Import.hpp"

#include <glm/vec3.hpp>

#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace ou::editor {

struct EditorContext;

struct ImportState {
    std::optional<edit::AssetRegistry> registry; // of `dir`
    std::filesystem::path dir;
    std::optional<edit::ImportSummary> last;               // the last import
    std::optional<edit::ExportResult> lastExport;
    std::map<std::string, std::string> changed;            // registry key -> its source's new SHA-256 (Check sources)
    bool focus = false;                                     // bring the panel to the front on its next draw
};

ImportState& importState(EditorContext& ctx);
// The open project's registry (loaded on first use, reloaded when the project changes); null without a project.
edit::AssetRegistry* registry(EditorContext& ctx);
// Lists the project's files again in the content catalog (after files were added or removed).
void relistContent(EditorContext& ctx);

// Each returns "" when done, else why not.
// Imports a model (.gltf .glb .obj) or texture (.png .jpg .jpeg) by extension; lists the project's files again.
std::string importFile(EditorContext& ctx, const std::filesystem::path& file, const edit::ImportFrame& frame, const std::string& name = {});
std::string reimportAsset(EditorContext& ctx, const std::string& key);
// Places model `key` in the current unit (a project mesh, through edit::Commands): at `at` (unit frame), else at the
// camera's pivot.
std::string placeModel(EditorContext& ctx, const std::string& key, std::optional<glm::vec3> at, bool collide, glm::vec3 scale = glm::vec3(1));
// Exports the Asset Inspector's asset: its decoded model as glTF, or (texture >= 0) that texture's mip as PNG.
std::string exportInspected(EditorContext& ctx, int texture = -1, size_t mip = 0);

} // namespace ou::editor
