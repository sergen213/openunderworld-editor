// The editor's registered commands: every menu item, toolbar button, shortcut and palette entry runs one of these.
#include <algorithm>
#include <cctype>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_misc.h>
#include <imgui.h>

#include "editor/EditorApp.hpp"
#include "editor/GameWindow.hpp"
#include "editor/ProjectShare.hpp"
#include "editor/LevelValidation.hpp"

namespace ou::editor {
namespace {

std::string notEditing(EditorContext& c) { return c.mode == Mode::Edit ? "" : "Stop Play / Simulate first."; }
std::string notRunning(EditorContext& c) { return c.mode != Mode::Edit ? "" : "Nothing is running: Play or Simulate first."; }

std::vector<edit::Key> selectedIntros(const EditorContext& c) {
    std::vector<edit::Key> out;
    for (const auto& k : c.selection.keys())
        if (k.kind == edit::Kind::Intro) out.push_back(k);
    return out;
}
// editBlocked(), else `extra`'s answer.
std::function<std::string(EditorContext&)> editing(std::function<std::string(EditorContext&)> extra = {}) {
    return [extra = std::move(extra)](EditorContext& c) -> std::string {
        if (auto why = c.editBlocked(); !why.empty()) return why;
        return extra ? extra(c) : "";
    };
}
std::string anySelected(EditorContext& c) { return c.selection.keys().empty() ? "Select instances first (Outliner)." : ""; }
std::string introsSelected(EditorContext& c) { return selectedIntros(c).empty() ? "Select placed objects (intros) first." : ""; }
// The selection's meta `field` set to true, or cleared when every one has it already (a toggle).
void toggleMeta(EditorContext& c, const char* field) {
    const auto& keys = c.selection.keys();
    const bool all = std::ranges::all_of(keys, [&](const edit::Key& k) { return c.meta(k).value(field, false); });
    c.report(c.edits->setMeta(keys, field, all ? nlohmann::json() : nlohmann::json(true)));
}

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
    r.add({"file.screenshot", "Save Screenshot", "File", ImGuiKey_F12,
           "The next frame as ou-editor-<frame>.ppm in the project's screenshots folder (no project: the working directory).", {},
           [](EditorContext& c) { c.notify.status("Screenshot: " + c.screenshot()); }});
    r.add({"file.new-project", "New Project...", "File", ImGuiKey_None, "A new project directory (outside the game directory).",
           [](EditorContext& c) { return c.mode == Mode::Edit ? "" : "Stop Play / Simulate first."; },
           [](EditorContext& c) { c.confirmDiscard("creating a project", [](EditorContext& x) { x.projectDialog = EditorContext::ProjectDialog::New; }); }});
    r.add({"file.open-project", "Open Project...", "File", ImGuiKey_None, "Opens a project: its overrides apply to the levels at once.",
           [](EditorContext& c) { return c.mode == Mode::Edit ? "" : "Stop Play / Simulate first."; },
           [](EditorContext& c) { c.confirmDiscard("opening another project", [](EditorContext& x) { x.projectDialog = EditorContext::ProjectDialog::Open; }); }});
    r.add({"file.save", "Save", "File", ImGuiMod_Ctrl | ImGuiKey_S, "Validates and writes the project's level documents (atomic, .bak kept).",
           [](EditorContext& c) { return c.project ? "" : "No project open."; }, [](EditorContext& c) { c.saveProject(); }});
    r.add({"file.save-all", "Save All", "File", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, "The project, the editor preferences and the layout.", {},
           [](EditorContext& c) {
               if (c.project) c.saveProject();
               for (const auto& p : c.panels) // the panels' visibility with the layout (EditorApp::shutdown does the same)
                   if (p->closable()) c.prefs.set("/panels/" + p->id(), p->visible);
               c.prefs.save();
               ImGui::SaveIniSettingsToDisk((Preferences::configDir() / "imgui.ini").string().c_str());
           }});
    r.add({"file.close-project", "Close Project", "File", ImGuiKey_None, "The levels return to the game data's own placement.",
           [](EditorContext& c) -> std::string {
               if (!c.project) return "No project open.";
               return c.mode == Mode::Edit ? "" : "Stop Play / Simulate first.";
           },
           [](EditorContext& c) { c.confirmDiscard("closing it", [](EditorContext& x) { x.closeProject(); }); }});
    r.add({"file.save-as", "Save Project As...", "File", ImGuiKey_None,
           "Writes the project, unsaved edits included, to a new directory, which becomes the open project (Save As / duplicate).",
           [](EditorContext& c) -> std::string {
               if (!c.project) return "No project open.";
               return notEditing(c);
           },
           [](EditorContext& c) { c.projectDialog = EditorContext::ProjectDialog::SaveAs; }});
    r.add({"file.project-settings", "Project Settings", "File", ImGuiKey_None,
           "Name, description, start level, game directory binding and the project's contents.",
           [](EditorContext& c) { return c.project ? "" : "No project open."; },
           [](EditorContext& c) {
               if (Panel* p = c.panel("Project Settings")) p->visible = true, ImGui::SetWindowFocus(p->id().c_str());
           }});
    r.add({"file.show-folder", "Show Project Folder", "File", ImGuiKey_None, "Opens the project directory in the file manager.",
           [](EditorContext& c) { return c.project ? "" : "No project open."; },
           [](EditorContext& c) {
               const std::string url = "file://" + c.project->dir().string();
               if (!SDL_OpenURL(url.c_str())) c.notify.error("cannot open " + url + ": " + SDL_GetError());
               else c.notify.status("Opened " + c.project->dir().string());
           }});
    r.add({"file.start-screen", "Start Screen", "File", ImGuiKey_None, "Recent projects, New Project and Open Project in one window.",
           notEditing, [](EditorContext& c) { c.startScreen = true; }});
    r.add({"file.exit", "Exit", "File", ImGuiKey_None, "Quits the editor (asks first when the project has unsaved changes).", {},
           [](EditorContext& c) { c.confirmExit(); }});
    // Edit
    r.add({"edit.clear-selection", "Clear Selection", "Edit", ImGuiKey_None, "Deselects every instance.",
           [](EditorContext& c) { return c.selection.empty() ? "Nothing is selected." : ""; }, [](EditorContext& c) { c.selection.clear(); }});
    r.add({"edit.focus-selection", "Focus Selection", "Edit", ImGuiKey_F, "Moves the editor camera to look at the selection.",
           [](EditorContext& c) -> std::string {
               if (c.flying) return "Not while flying (right mouse button held).";
               return c.selectionPosition() ? "" : "Select an object first.";
           },
           [](EditorContext& c) { c.focusSelection(); }});
    r.add({"edit.undo", "Undo", "Edit", ImGuiMod_Ctrl | ImGuiKey_Z, "Undoes the last edit.",
           editing([](EditorContext& c) { return c.history.canUndo() ? "" : "Nothing to undo."; }), [](EditorContext& c) { c.edits->undo(); }, {},
           ImGuiKey_None, [](EditorContext& c) { return c.history.canUndo() ? "Undo " + c.history.undoLabel() : std::string("Undo"); }});
    r.add({"edit.redo", "Redo", "Edit", ImGuiMod_Ctrl | ImGuiKey_Y, "Redoes the last undone edit (also Ctrl+Shift+Z).",
           editing([](EditorContext& c) { return c.history.canRedo() ? "" : "Nothing to redo."; }), [](EditorContext& c) { c.edits->redo(); }, {},
           ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z,
           [](EditorContext& c) { return c.history.canRedo() ? "Redo " + c.history.redoLabel() : std::string("Redo"); }});
    r.add({"edit.duplicate", "Duplicate", "Edit", ImGuiMod_Ctrl | ImGuiKey_D, "New editor instances copying the selected objects, 100 units along +X.",
           editing(introsSelected), [](EditorContext& c) {
               const auto r = c.edits->duplicate(selectedIntros(c), {100, 0, 0});
               if (!c.report(r)) return;
               c.selection.clear();
               for (const auto& k : r.created) c.selection.add(k);
           }});
    r.add({"edit.delete", "Delete", "Edit", ImGuiKey_Delete,
           "Removes the selected objects (game objects get a tombstone in the project; the game data is untouched).", editing(introsSelected),
           [](EditorContext& c) {
               if (c.report(c.edits->remove(selectedIntros(c)))) c.selection.clear();
           }});
    r.add({"edit.rename", "Rename...", "Edit", ImGuiKey_F2, "The editor label (shown in the Outliner; the game never reads it).",
           editing([](EditorContext& c) { return c.selection.keys().size() == 1 ? "" : "Select exactly one instance."; }), [](EditorContext& c) {
               const edit::Key k = *c.selection.primary();
               c.prompt = EditorContext::Prompt{"Rename", "Label for " + k.unit + "/" + k.local() + " (empty: none)", c.meta(k).value("label", ""), true,
                                                {"Rename", "Cancel"}, [k](EditorContext& x, size_t b, const std::string& text) {
                                                    if (b == 0 && x.edits) x.report(x.edits->setMeta(std::span(&k, 1), "label", text.empty() ? nlohmann::json() : nlohmann::json(text)));
                                                }};
           }});
    r.add({"edit.group", "Group...", "Edit", ImGuiMod_Ctrl | ImGuiKey_G, "Puts the selection into a named Outliner group (editor metadata).",
           editing(anySelected), [](EditorContext& c) {
               const auto keys = c.selection.keys();
               c.prompt = EditorContext::Prompt{"Group", "Group name for " + std::to_string(keys.size()) + " instance(s)", "", true, {"Group", "Cancel"},
                                                [keys](EditorContext& x, size_t b, const std::string& text) {
                                                    if (b == 0 && x.edits && !text.empty()) x.report(x.edits->setMeta(keys, "group", text));
                                                }};
           }});
    r.add({"edit.ungroup", "Ungroup", "Edit", ImGuiKey_None, "Takes the selection out of its group.", editing(anySelected),
           [](EditorContext& c) { c.report(c.edits->setMeta(c.selection.keys(), "group", nlohmann::json())); }});
    r.add({"edit.toggle-hidden", "Hide / Show", "Edit", ImGuiKey_H, "Hides the selection in the editor viewport only (saved in the project; the game shows it).",
           editing(anySelected), [](EditorContext& c) { toggleMeta(c, "hidden"); }});
    r.add({"edit.toggle-locked", "Lock / Unlock", "Edit", ImGuiKey_None, "Locked instances refuse moves, property edits and deletion.",
           editing(anySelected), [](EditorContext& c) { toggleMeta(c, "locked"); }});
    r.add({"edit.select-same-type", "Select Same Type", "Edit", ImGuiKey_None, "Every loaded object of the primary's object type.",
           [](EditorContext& c) -> std::string {
               const edit::Instance* in = c.primaryInstance();
               return in && in->key.kind == edit::Kind::Intro ? "" : "Select a placed object first.";
           },
           [](EditorContext& c) {
               const uint16_t type = c.primaryInstance()->objectId;
               const edit::Key primary = *c.selection.primary();
               c.selection.clear();
               for (const auto& in : c.instances.all())
                   if (in.key.kind == edit::Kind::Intro && in.objectId == type && in.key != primary) c.selection.add(in.key);
               c.selection.add(primary);
           }});
    r.add({"edit.copy-key", "Copy Key", "Edit", ImGuiKey_None, "The selection's keys (unit/kind:id, one per line) to the clipboard.", anySelected,
           [](EditorContext& c) {
               std::string all;
               for (const auto& k : c.selection.keys()) all += k.unit + "/" + k.local() + "\n";
               ImGui::SetClipboardText(all.c_str());
           }});
    // View: viewport tools (ViewportTools.cpp, panels/ViewportPanel.cpp)
    using Tool = EditorContext::Tool;
    const std::pair<Tool, const char*> tools[] = {{Tool::Select, "select"}, {Tool::Move, "move"}, {Tool::Rotate, "rotate"}, {Tool::Scale, "scale"}};
    const ImGuiKey toolKeys[] = {ImGuiKey_Q, ImGuiKey_W, ImGuiKey_E, ImGuiKey_R};
    const char* toolTips[] = {"Click and box selection only, no gizmo.", "Translate gizmo: arrows move along an axis, squares in a plane.",
                              "Rotate gizmo: rings turn about an axis.", "Scale gizmo: along an axis, the centre scales uniformly."};
    for (int i = 0; i < 4; ++i) {
        std::string label = tools[i].second;
        label[0] = char(std::toupper(label[0]));
        r.add({std::string("view.tool-") + tools[i].second, label + " Tool", "View", toolKeys[i], toolTips[i], {},
               [t = tools[i].first](EditorContext& c) { c.view.tool = t, c.saveViewSettings(); },
               [t = tools[i].first](EditorContext& c) { return c.view.tool == t; }});
    }
    const auto toggle = [&](const char* id, const char* label, ImGuiKeyChord key, const char* tip, bool EditorContext::ViewportSettings::*field) {
        r.add({id, label, "View", key, tip, {}, [field](EditorContext& c) { c.view.*field = !(c.view.*field), c.saveViewSettings(); },
               [field](EditorContext& c) { return c.view.*field; }});
    };
    toggle("view.toggle-space", "Local Axes", ImGuiMod_Ctrl | ImGuiKey_GraveAccent, "Gizmo axes along the primary's own rotation (off: world axes).",
           &EditorContext::ViewportSettings::local);
    toggle("view.snap-grid", "Snap to Grid", ImGuiKey_None, "Move puts the pivot on the world grid (step beside the button).",
           &EditorContext::ViewportSettings::snapGrid);
    toggle("view.snap-angle", "Snap Rotation", ImGuiKey_None, "Rotate turns in steps of the angle beside the button (degrees).",
           &EditorContext::ViewportSettings::snapAngle);
    toggle("view.snap-scale", "Snap Scale", ImGuiKey_None, "Scale changes in steps of the value beside the button.", &EditorContext::ViewportSettings::snapScale);
    toggle("view.surface-snap", "Surface Snapping", ImGuiKey_None, "Move drops the selection onto the surface under the cursor (also while V is held).",
           &EditorContext::ViewportSettings::surface);
    toggle("view.align-normal", "Align to Surface", ImGuiKey_None, "Surface snapping also turns the selection's up axis to the surface normal.",
           &EditorContext::ViewportSettings::alignNormal);
    r.add({"view.frame-all", "Frame All", "View", ImGuiKey_Home, "The camera sees every instance of the current unit.",
           [](EditorContext& c) -> std::string { return c.flying ? "Not while flying (right mouse button held)." : ""; },
           [](EditorContext& c) { c.frameAll(); }});
    r.add({"view.drop-to-surface", "Drop to Surface", "View", ImGuiKey_End, "Each selected instance straight down onto the first surface below it.",
           editing(anySelected), [](EditorContext& c) { c.report(c.dropToSurface()); }});
    for (int n = 1; n <= 9; ++n) {
        const std::string s = std::to_string(n);
        const auto noProject = [](EditorContext& c) -> std::string { return c.project ? "" : "Bookmarks are saved in the project: open one first."; };
        r.add({"view.bookmark-store-" + s, "Store Camera Bookmark " + s, "View", ImGuiMod_Ctrl | ImGuiKey(ImGuiKey_0 + n),
               "Saves the camera for this unit in the project.", noProject, [n](EditorContext& c) {
                   if (const auto why = c.storeBookmark(n); !why.empty()) c.notify.error(why);
               }});
        r.add({"view.bookmark-recall-" + s, "Camera Bookmark " + s, "View", ImGuiKey(ImGuiKey_0 + n), "Moves the camera to the stored bookmark.",
               noProject, [n](EditorContext& c) {
                   if (const auto why = c.recallBookmark(n); !why.empty()) c.notify.error(why);
               }});
    }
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
           "Play from the level start in the viewport: the world ticks with game input; click the viewport to control Lara, "
           "Shift+F1 releases the mouse, Esc stops. Stop loads the level fresh, exactly as it was before Play.",
           notEditing, [](EditorContext& c) { c.play(Mode::Play); }});
    r.add({"play.from-selection", "Play from Selection", "Play", ImGuiKey_None,
           "Play with Lara at the selected player start or instance (dropped onto the floor below it), facing the editor camera's way.",
           [](EditorContext& c) -> std::string {
               if (c.mode != Mode::Edit) return "Stop Play / Simulate first.";
               return c.selection.primary() ? "" : "Select a player start or any instance first.";
           },
           [](EditorContext& c) { c.play(Mode::Play, EditorContext::PlayFrom::Selection); }});
    r.add({"play.from-camera", "Play from Here", "Play", ImGuiMod_Ctrl | ImGuiMod_Alt | ImGuiKey_P,
           "Play with Lara on the ground below the editor camera (the first collision surface straight down), facing the camera's way.",
           notEditing, [](EditorContext& c) { c.play(Mode::Play, EditorContext::PlayFrom::Camera); }});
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
    r.add({"play.restart", "Restart", "Play", ImGuiKey_None, "The running session again from its start: the level loaded fresh, Lara at the same place.",
           notRunning, [](EditorContext& c) { c.restart(); }});
    r.add({"play.stop", "Stop", "Play", ImGuiKey_Escape, "Ends Play / Simulate: the level loads fresh, exactly as it was before Play.",
           notRunning, [](EditorContext& c) { c.stop(); }});
    r.add({"play.stop-keep", "Stop and Keep Simulation Changes", "Play", ImGuiKey_None,
           "Stops, then the selected placed objects' runtime positions / rotations (where the run moved them) become one undoable "
           "edit of the project.",
           [](EditorContext& c) -> std::string {
               if (c.mode == Mode::Edit) return "Nothing is running.";
               if (!c.project) return "Open a project first: kept changes are project edits.";
               return c.runtimeChanges().empty() ? "Select placed objects the run moved (unlocked)." : "";
           },
           [](EditorContext& c) { c.stop(true); }});
    // Tools, Help
    r.add({"tools.validate", "Validate Level", "Tools", ImGuiKey_None,
           "Checks the open project and the loaded units (project records, deleted intros still named, duplicate uids, non-finite "
           "transforms, intros outside their unit) and shows the result in the Validation panel.",
           {}, [](EditorContext& c) {
               validateLevel(c);
               if (Panel* p = c.panel("Validation")) p->visible = true, ImGui::SetWindowFocus(p->id().c_str());
           }});
    r.add({"tools.palette", "Command Palette...", "Tools", ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P, "Search and run any command.", {},
           [](EditorContext& c) { c.commands.openPalette(); }});
    r.add({"tools.metrics", "UI Metrics", "Tools", ImGuiKey_None, "Dear ImGui's metrics and debugger window.", {},
           [](EditorContext& c) { c.showMetrics = !c.showMetrics; }, [](EditorContext& c) { return c.showMetrics; }});
    r.add({"help.about", "About OpenUnderworld Editor", "Help", ImGuiKey_None, "The editor's version, renderer and licences.", {},
           [](EditorContext& c) { c.showAbout = true; }});
    registerGameWindowCommands(r); // Play in Game Window (GameWindow.cpp)
    registerProjectShareCommands(r); // Install to Game, Export / Import Package (ProjectShare.cpp)
}

} // namespace ou::editor
