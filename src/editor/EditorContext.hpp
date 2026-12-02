// The editor's services and session state (docs/ARCHITECTURE.md §5), shared by EditorApp (the engine hooks, the UI
// frame), the panels and the commands: the live engine (HostContext), the ou_edit data model (project, history, live
// edit commands, instance index), the selection, the command registry, notifications, preferences; the mode (Edit /
// Play / Simulate) with the operations that switch it, the editor camera and the viewport's rectangle.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "app/game/EditorHooks.hpp"
#include "edit/Commands.hpp"
#include "edit/History.hpp"
#include "edit/InstanceIndex.hpp"
#include "edit/Project.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/LogCapture.hpp"
#include "editor/Notifications.hpp"
#include "editor/Panel.hpp"
#include "editor/Preferences.hpp"
#include "editor/Selection.hpp"
#include "save/Save.hpp"

namespace ou::editor {

enum class Mode : uint8_t {
    Edit,     // the world does not tick; editor camera
    Play,     // the world ticks with game input from the viewport; game camera; Stop restores the world
    Simulate, // the world ticks without player input; editor camera; Stop restores the world
};

struct EditorContext {
    // ---- services ----
    app::HostContext* host = nullptr; // set from EditorHooks::start on
    LogCapture* log = nullptr;        // null: stderr could not be captured
    std::optional<edit::Project> project; // the open project, if any
    edit::History history;
    std::unique_ptr<edit::Commands> edits; // live edit commands on `project` (null without one)
    edit::InstanceIndex instances;         // refreshInstances() keeps it current
    uint64_t instancesRevision = 0;        // bumps when the index rebuilt
    uint64_t historyRevision = 0;          // bumps on every History change (documents changed)
    Selection selection;
    CommandRegistry commands;
    Notifications notify;
    Preferences prefs;
    std::map<uint16_t, std::string> objectList; // objectlist.txt
    std::vector<std::unique_ptr<Panel>> panels;

    // ---- session ----
    Mode mode = Mode::Edit;
    bool paused = false, stepPending = false;
    bool gameInput = false; // Play: the viewport has the game's input (relative mouse); Shift+F1 releases it
    double timeScale = 1;
    std::optional<save::SaveGame> snapshot; // the world at Play / Simulate (Stop restores it)
    uint64_t frames = 0;     // editor frames drawn (not loading ones)
    uint64_t markTicks = 0;  // World::ticks() at the editor test's last mark
    uint64_t playTicks = 0;  // World::ticks() at the last Play / Simulate (the snapshot's)

    EditorCamera camera;
    bool flying = false, panning = false, orbiting = false;

    // The Viewport panel: its rectangle (logical window coordinates, last frame), hovered, the scene rect sent
    std::array<float, 4> viewportRect{0, 0, 0, 0};
    bool viewportHovered = false;
    std::optional<render::ScreenRect> sceneRect;

    bool resetLayout = false, showAbout = false, showMetrics = false;

    // ---- project ----
    std::filesystem::path gameDir;     // --game-dir (projects may not live inside it); empty: unknown
    edit::OriginalUnits originals;     // the game data's own units (validation, effective values), cached
    bool recovered = false;            // documents replaced by their autosaves since the last save: unsaved
    double lastAutosave = 0;           // Notifications::now() of the last autosave (or open)
    bool dragActive = false;           // a Details drag is in progress: its merged transaction is still growing
    // A modal question (unsaved changes, recovery, rename, group name); `done` gets the button index pressed (the
    // last = cancel / closed) and the text field's value.
    struct Prompt {
        std::string title, message, text;
        bool input = false;
        std::vector<std::string> buttons;
        std::function<void(EditorContext&, size_t button, const std::string& text)> done;
    };
    std::optional<Prompt> prompt;
    enum class ProjectDialog : uint8_t { None, New, Open };
    ProjectDialog projectDialog = ProjectDialog::None;

    bool dirty() const { return project && (history.dirty() || recovered); }
    std::string newProject(const std::filesystem::path& dir, std::string name); // "" = created and open
    std::string openProject(const std::filesystem::path& dir);                  // "" = open
    void closeProject();
    bool saveProject(); // false: refused (validation problems, a write error: notified)
    void autosave();
    // Runs `then` now when nothing is unsaved, else asks Save / Discard / Cancel first (`what`: "Open Project", ...).
    void confirmDiscard(const std::string& what, std::function<void(EditorContext&)> then);
    // Why an edit command cannot run now ("" = it can): no project, not in Edit mode.
    std::string editBlocked() const;
    // A command's result told to the user (its error, its warnings); returns ok.
    bool report(const edit::Result& r);
    // After History changes: the index and (for data edits) the render scene follow once no drag is open.
    void settle();
    // The meta field of a key in the open project's document (null: none / no project).
    nlohmann::json meta(const edit::Key& k) const;
    std::vector<std::string> recentProjects() const;

    // ---- operations ----
    std::string play(Mode m); // "" = started, else why not
    void stop();              // back to Edit, the world restored
    void togglePause();
    void openLevel(const std::string& unit, std::optional<game::Spawn> spawn = std::nullopt);
    void startChapter(int chapter);
    void screenshot(); // ou-editor-<frame>.ppm in the working directory

    // Rebuilds the instance index when the loaded units changed (in Edit also when script objects, enemies or the
    // scene did; while the world ticks those churn, and the index is only re-read when units load) and drops selected
    // instances that are gone.
    void refreshInstances();
    const edit::Instance* primaryInstance() const;
    std::optional<glm::vec3> position(const edit::Key& k) const; // world; a script object's live origin when it has one
    std::optional<glm::vec3> selectionPosition() const;          // the primary's
    void focusSelection();

    Panel* panel(std::string_view id) const;

    // The history listener (once, from the constructor on): edits mark the index and scene stale.
    EditorContext();
    EditorContext(const EditorContext&) = delete;
    EditorContext& operator=(const EditorContext&) = delete;

private:
    void attachEdits(); // Commands on `project`, hooks wired, overrides published
    void reenter();     // the current unit again with the published overrides, scene re-decoded
    void moveMeshes(int32_t uid, const glm::mat4& world);
    void addRecent(const std::filesystem::path& dir);
    uint64_t indexedUnits_ = UINT64_MAX; // World::unitsVersion() at the last refresh while ticking
    uint64_t indexedScene_ = UINT64_MAX; // HostContext::sceneVersion the index was built with
    bool indexStale_ = false, sceneStale_ = false;
};

} // namespace ou::editor
