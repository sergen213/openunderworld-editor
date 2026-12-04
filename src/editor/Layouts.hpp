// Workspace layouts (docs/workflow.md): built-in presets (the default dock arrangement with the panels a task needs
// open) and named layouts the user saves (Dear ImGui's ini blob: docking, window places; plus which panels are open),
// kept in the preferences under "/layouts/<name>". Window > Layouts and the "window.layout-*" commands use them.
#pragma once

#include <set>
#include <string>
#include <vector>

namespace ou::editor {

struct EditorContext;
class CommandRegistry;

struct LayoutPreset {
    const char* id;   // "level-design": command "window.layout-level-design"
    const char* name; // "Level Design"
    std::vector<const char*> panels; // open in it (the rest closed)
};
const std::vector<LayoutPreset>& layoutPresets();

// The panels the next default layout opens (EditorApp::buildDefaultLayout): the preset asked for last, else the
// default workspace's. Consumes the request and records it as the current layout.
std::set<std::string> takeLayoutPanels(EditorContext& ctx);

std::string applyPreset(EditorContext& ctx, const std::string& id); // "" = applied (the dock arrangement next frame)
std::string saveLayout(EditorContext& ctx, const std::string& name); // the current docking and open panels
std::string loadLayout(EditorContext& ctx, const std::string& name); // applied before the next frame
std::string deleteLayout(EditorContext& ctx, const std::string& name);
std::vector<std::string> savedLayouts(const EditorContext& ctx);
std::string currentLayout(const EditorContext& ctx); // the preset / saved layout applied last ("" none)

// Between frames (before ImGui::NewFrame): a loadLayout's docking applied.
void applyPendingLayout(EditorContext& ctx);
// The Window menu's Layouts submenu.
void layoutMenu(EditorContext& ctx);
void registerLayoutCommands(CommandRegistry& r);

} // namespace ou::editor
