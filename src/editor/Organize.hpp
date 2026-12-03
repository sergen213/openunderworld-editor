// World organisation and arranging (docs/level-tools.md): copy / paste through the clipboard, replacing the selection's
// type, align / distribute / mirror / randomise, layers, tags, selection sets, the outliner's filter (saved by name) and
// the units' streaming structure (level sections). Data in edit/Organization, edit/Arrange, edit/Clipboard.
#pragma once

#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "edit/Arrange.hpp"
#include "edit/InstanceIndex.hpp"

namespace ou::editor {

struct EditorContext;
class CommandRegistry;

std::string copySelection(EditorContext& ctx); // "" = copied (system clipboard + the editor's own copy)
// Pastes the clipboard into the current unit, centred at `world` (default: the camera pivot); selects the new objects.
std::string pasteClipboard(EditorContext& ctx, std::optional<glm::vec3> world = std::nullopt);
std::string replaceSelection(EditorContext& ctx, uint16_t objectId); // every selected intro becomes `objectId`
enum class ArrangeOp { Align, Distribute, Mirror, Randomise };
std::string arrangeSelection(EditorContext& ctx, ArrangeOp op, int axis, edit::AlignTo to = edit::AlignTo::Centre);

// The intro script's native base type ("triggervolumebase", ...; "" none / unknown), cached per unit and script.
const std::string& scriptBase(EditorContext& ctx, const edit::Instance& in);
// The outliner's filter widgets beyond the search box: kinds, layer, the Filters popup (unit, tag, modified only, script
// type, saved filters). True when the filter changed.
bool outlinerFilterBar(EditorContext& ctx);
// The instance metadata's layer is hidden in the open project (viewport drawing and picking skip it).
bool hiddenByLayer(const EditorContext& ctx, const nlohmann::json& meta);

void organizePanel(EditorContext& ctx); // the Organize panel's body
void registerOrganizeCommands(CommandRegistry& r);

std::optional<std::string> organizeTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s);
std::optional<nlohmann::json> organizeTestProbe(EditorContext& ctx, const std::string& n);

} // namespace ou::editor
