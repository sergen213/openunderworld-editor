// The editor's registered commands: every menu item, toolbar button, shortcut and palette entry runs one of these.
#include <imgui.h>

#include "editor/EditorApp.hpp"

namespace ou::editor {
namespace {

std::string notEditing(EditorContext& c) { return c.mode == Mode::Edit ? "" : "Stop Play / Simulate first."; }
std::string notRunning(EditorContext& c) { return c.mode != Mode::Edit ? "" : "Nothing is running: Play or Simulate first."; }

} // namespace

void EditorApp::registerCommands() {
    CommandRegistry& r = ctx_.commands;
    // File
    r.add({"file.open-level", "Open Level...", "File", ImGuiKey_None, "The Content Browser's Levels tab: double-click a unit.", {},
           [](EditorContext& c) {
               if (Panel* p = c.panel("Content Browser")) p->visible = true, ImGui::SetWindowFocus(p->id().c_str());
           }});
    r.add({"file.reload-level", "Reload Level", "File", ImGuiKey_None, "Loads the current unit again at its player start.", notEditing,
           [](EditorContext& c) { c.openLevel(c.host->world->currentUnit().data.name); }});
    r.add({"file.screenshot", "Save Screenshot", "File", ImGuiKey_F12, "The next frame as ou-editor-<frame>.ppm in the working directory.", {},
           [](EditorContext& c) {
               c.screenshot();
               c.notify.status("Screenshot: ou-editor-" + std::to_string(c.frames) + ".ppm");
           }});
    r.add({"file.exit", "Exit", "File", ImGuiKey_None, "", {}, [](EditorContext& c) { c.host->quit(); }});
    // Edit
    r.add({"edit.clear-selection", "Clear Selection", "Edit", ImGuiKey_None, "",
           [](EditorContext& c) { return c.selection.empty() ? "Nothing is selected." : ""; }, [](EditorContext& c) { c.selection.clear(); }});
    r.add({"edit.focus-selection", "Focus Selection", "Edit", ImGuiKey_F, "Moves the editor camera to look at the selection.",
           [](EditorContext& c) -> std::string {
               if (c.flying) return "Not while flying (right mouse button held).";
               return c.selectionPosition() ? "" : "Select an object first.";
           },
           [](EditorContext& c) { c.focusSelection(); }});
    // Window
    for (const auto& p : ctx_.panels) {
        if (!p->closable()) continue;
        Panel* panel = p.get();
        r.add({"window." + p->id(), p->id(), "Window", ImGuiKey_None, "Shows or hides the panel.", {},
               [panel](EditorContext&) { panel->visible = !panel->visible; }, [panel](EditorContext&) { return panel->visible; }});
    }
    r.add({"window.reset-layout", "Reset Layout", "Window", ImGuiKey_None, "Every panel back in its default dock, shown.", {},
           [](EditorContext& c) { c.resetLayout = true; }});
    // Play
    r.add({"play.play", "Play", "Play", ImGuiMod_Alt | ImGuiKey_P,
           "Play in the viewport: the world ticks with game input; click the viewport to control Lara, Shift+F1 releases the "
           "mouse, Esc stops. Stop restores the world as it was.",
           notEditing, [](EditorContext& c) { c.play(Mode::Play); }});
    r.add({"play.simulate", "Simulate", "Play", ImGuiMod_Alt | ImGuiKey_S,
           "Physics, scripts and AI tick without player input; the editor camera stays free.", notEditing,
           [](EditorContext& c) { c.play(Mode::Simulate); }});
    r.add({"play.pause", "Pause", "Play", ImGuiKey_Pause, "Pauses or resumes the running session.", notRunning,
           [](EditorContext& c) { c.togglePause(); }, [](EditorContext& c) { return c.paused; }});
    r.add({"play.step", "Step One Tick", "Play", ImGuiKey_None, "Runs exactly one 1/60 s tick.",
           [](EditorContext& c) -> std::string {
               if (c.mode == Mode::Edit) return "Nothing is running: Play or Simulate first.";
               return c.paused ? "" : "Pause first: Step runs exactly one 1/60 s tick.";
           },
           [](EditorContext& c) { c.stepPending = true; }});
    r.add({"play.stop", "Stop", "Play", ImGuiKey_Escape, "Ends Play / Simulate and restores the world.",
           [](EditorContext& c) { return c.mode != Mode::Edit ? "" : "Nothing is running."; }, [](EditorContext& c) { c.stop(); }});
    // Tools, Help
    r.add({"tools.palette", "Command Palette...", "Tools", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P, "Search and run any command.", {},
           [](EditorContext& c) { c.commands.openPalette(); }});
    r.add({"tools.metrics", "UI Metrics", "Tools", ImGuiKey_None, "Dear ImGui's metrics and debugger window.", {},
           [](EditorContext& c) { c.showMetrics = !c.showMetrics; }, [](EditorContext& c) { return c.showMetrics; }});
    r.add({"help.about", "About OpenUnderworld Editor", "Help", ImGuiKey_None, "", {}, [](EditorContext& c) { c.showAbout = true; }});
}

} // namespace ou::editor
