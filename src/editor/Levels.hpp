// Level management and measuring (docs/level-tools.md "Levels", "Measuring"): the install's units with their metadata
// (edit::UnitInfo from the palette scan), per-level notes, previews captured from the viewport (cached in the project),
// variants / export / import of a unit's override set (edit/LevelFiles), the measurement tool and bounds display.
#pragma once

#include <optional>
#include <string>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

namespace ou::editor {

struct EditorContext;
class CommandRegistry;

// Viewport work of these tools (LevelTools' viewportLevelInput calls it): measurement clicks and lines, bounds boxes,
// the preview capture's frames. True: it took the mouse.
bool levelViewportTools(EditorContext& ctx, glm::vec2 at, glm::vec2 size, bool hovered);

std::string capturePreview(EditorContext& ctx);  // the current unit seen from above, cached as its preview; "" = started
std::string saveVariant(EditorContext& ctx, const std::string& unit, const std::string& name);
std::string loadVariant(EditorContext& ctx, const std::string& name);
std::string exportLevel(EditorContext& ctx, const std::string& unit, const std::string& path); // "" = written
std::string importLevelFile(EditorContext& ctx, const std::string& path);

void levelsPanel(EditorContext& ctx);
void registerLevelCommands(CommandRegistry& r);

std::optional<std::string> levelsTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s);
std::optional<nlohmann::json> levelsTestProbe(EditorContext& ctx, const std::string& n);

} // namespace ou::editor
