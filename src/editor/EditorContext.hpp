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
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>
#include <variant>

#include <glm/glm.hpp>

#include "app/game/EditorHooks.hpp"
#include "edit/Picking.hpp"
#include "edit/Commands.hpp"
#include "edit/History.hpp"
#include "edit/InstanceIndex.hpp"
#include "edit/Project.hpp"
#include "editor/AnimEditor.hpp"
#include "editor/AnimWorkbench.hpp"
#include "editor/AudioWorkbench.hpp"
#include "editor/FxWorkbench.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/LogCapture.hpp"
#include "editor/Notifications.hpp"
#include "editor/Panel.hpp"
#include "editor/Preferences.hpp"
#include "editor/RuntimeLog.hpp"
#include "editor/Console.hpp"
#include "edit/Validation.hpp"
#include "editor/RenderSettings.hpp"
#include "editor/Selection.hpp"
#include "game/EventGraph.hpp"
#include "save/Save.hpp"

namespace ou::editor {

enum class Mode : uint8_t {
    Edit,     // the world does not tick; editor camera
    Play,     // the world ticks with game input from the viewport; game camera; Stop restores the world
    Simulate, // the world ticks without player input; editor camera; Stop restores the world
};

struct ContentServices; // Content.hpp
struct LevelServices;   // LevelTools.hpp
struct GameWindow;      // GameWindow.hpp
class AgentServices;    // Agent.hpp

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
    RuntimeLog runtime; // recent ticks' script events, costs and calls (the runtime panels)
    Console console;    // the Console panel's interpreter, output and history
    std::optional<Severity> logFocus; // the status bar's counter clicked: the Log panel shows only that severity once
    std::vector<edit::Issue> validation; // the last validateLevel run (Validation panel)
    uint64_t validatedFrame = 0;         // its frame; 0 = never run
    RenderView render; // view mode, render overlays, the launch's graphics (RenderSettings.hpp)
    std::map<uint16_t, std::string> objectList; // objectlist.txt
    std::vector<std::unique_ptr<Panel>> panels;
    std::shared_ptr<ContentServices> content; // asset catalog, thumbnails (content(ctx) makes it; Content.hpp)
    AgentServices* agent = nullptr; // the agent bridge's editor side (EditorApp owns it; null in --list-commands)
    std::shared_ptr<LevelServices> levelTools; // placement palette, trigger handles (level(ctx) makes it; LevelTools.hpp)
    std::shared_ptr<GameWindow> gameWin;      // the standalone game started from the editor (gameWindow(ctx); GameWindow.hpp)

    // ---- session ----
    Mode mode = Mode::Edit;
    bool paused = false, stepPending = false;
    bool gameInput = false; // Play: the viewport has the game's input (relative mouse); Shift+F1 releases it
    double timeScale = 1;    // 0.1 .. 4 (kMinTimeScale .. kMaxTimeScale)
    static constexpr double kMinTimeScale = 0.1, kMaxTimeScale = 4;
    uint64_t frames = 0;     // editor frames drawn (not loading ones)
    uint64_t markTicks = 0;  // World::ticks() at the editor test's last mark
    uint64_t markNs = 0;     // SDL_GetTicksNS() at the editor test's last mark (pie.tickRate)
    uint64_t playTicks = 0;  // World::ticks() at the last Play / Simulate / Restart

    // ---- Play in Editor (docs/pie.md) ----
    // How the Edit world was loaded: Stop makes a fresh World of it (HostContext::reloadWorld), which is exactly what
    // was there before Play (the Edit world never ticks). Empty unit: the World's current unit.
    std::string editUnit;
    std::optional<game::Spawn> editSpawn;
    enum class PlayFrom : uint8_t { Start, Selection, Camera };
    struct RuntimePlacement {
        glm::vec3 origin{0};          // world frame
        std::optional<glm::vec3> rot; // Euler radians (script objects; enemies keep their intro's)
    };
    struct PlaySession {
        std::string unit; // reloadWorld's arguments at Stop / Restart
        std::optional<game::Spawn> spawn;
        int chapter = 0;
        uint64_t editHash = 0; // World::stateHash of the Edit world at Play
        EditorCamera camera;   // the editor's view and selection, back at Stop
        std::vector<edit::Key> selection;
        std::map<int32_t, RuntimePlacement> origins; // placed things' runtime placement at Play (Keep Simulation Changes)
        std::optional<std::pair<std::string, game::Spawn>> from; // playFrom's (unit, spawn in its frame), Restart repeats it
        glm::vec3 fromWorld{0};                                  // the same in the world frame
    };
    std::optional<PlaySession> session; // while Play / Simulate runs
    std::optional<uint64_t> lastEditHash; // the last session's editHash (kept after Stop: the restore check)
    std::filesystem::path lastScreenshot;  // the last screenshot() file
    // Stop's follow-ups once the fresh World exists (refreshInstances notices the new World): the selection back, the
    // kept runtime transforms applied as one edit.
    std::vector<edit::Key> pendingSelection;
    std::vector<std::pair<edit::Key, edit::Transform>> pendingKeep;

    EditorCamera camera;
    bool flying = false, panning = false, orbiting = false;

    // The Viewport panel: its rectangle (logical window coordinates, last frame), hovered, the scene rect sent
    std::array<float, 4> viewportRect{0, 0, 0, 0};
    bool viewportHovered = false;
    std::optional<render::ScreenRect> sceneRect;

    bool resetLayout = false, showAbout = false, showMetrics = false;

    // ---- viewport editing (ViewportTools.cpp) ----
    enum class Tool : uint8_t { Select, Move, Rotate, Scale };
    struct ViewportSettings { // the toolbar's and the Show menu's; persisted in the preferences (/viewport)
        Tool tool = Tool::Move;
        bool local = false; // gizmo axes: the primary's own (local) or the world's
        bool snapGrid = false, snapAngle = false, snapScale = false;
        float grid = 50, angle = 15, scaleStep = 0.1f;
        bool surface = false, alignNormal = false; // Move drops onto the surface under the cursor (also while V is held)
        bool showMarkers = true, showTriggers = false, showLights = true, showWater = false, showPortals = false;
    } view;
    render::Camera viewCamera; // the scene camera the last frame drew (picking, gizmo, box select)
    // An open gizmo / test transform: the selection as it was when it began, each change applied to that.
    struct TransformDrag {
        std::vector<edit::Key> keys;
        std::vector<glm::mat4> world;  // world matrix at the start (unit frame + unit offset)
        std::vector<glm::vec3> offset; // the unit's offset (world = unit frame + offset)
        std::vector<glm::mat4> box;    // where each one's index bounds were drawn at the start (selection highlight)
        glm::mat4 pivot{1};            // the gizmo's matrix at the start (world)
        uint64_t mergeKey = 0;
    };
    std::optional<TransformDrag> transformDrag;
    glm::mat4 transformTotal{1}; // the open drag's world-space change (selection highlight follows it)

    void loadViewSettings();
    void saveViewSettings();
    // The scene's rectangle in logical (ImGui) coordinates converted: window pixel of a logical point.
    std::optional<edit::Ray> rayAt(glm::vec2 logical) const;
    // Nearest pickable hit along the ray: collision and render meshes (editor-hidden meshes skipped, moved meshes where
    // they are now), its instance resolved. `skip`: colliders of these uids are seen through (surface snapping).
    std::optional<edit::PickHit> pickRay(const edit::Ray& ray, bool meshes = true, const std::set<int32_t>& skip = {}) const;
    // Click at a logical point: select what is there (`mod`: 0 replace, 1 add (Shift), 2 toggle (Ctrl)); nothing there
    // clears (replace only). Returns the key picked.
    std::optional<edit::Key> clickSelect(glm::vec2 logical, int mod);
    // Box select over the logical rectangle: instances whose world origin projects inside (`add`: keep the selection).
    size_t boxSelect(glm::vec2 a, glm::vec2 b, bool add);
    std::optional<glm::vec2> toScreen(glm::vec3 world) const; // logical point of a world position (nullopt: behind / off)
    // The gizmo's matrix for the selection (nullopt: nothing transformable): primary's frame for one, the centroid
    // (axes per `view.local`: the primary's rotation) for several.
    std::optional<glm::mat4> gizmoMatrix() const;
    // Transform drags: begin captures the selection (its error, "" = begun), update applies `total` (world space) to every
    // captured instance as one merged transaction, end closes it.
    std::string beginTransform(const glm::mat4& pivot);
    edit::Result updateTransform(const glm::mat4& total);
    void endTransform();
    // Surface snapping: the change that moves the pivot onto the surface under `logical` (aligned to its normal when
    // view.alignNormal), the selection seen through. nullopt: no surface there.
    std::optional<glm::mat4> surfaceTotal(glm::vec2 logical) const;
    edit::Result dropToSurface(); // every selected instance straight down onto the first surface below it
    void frameAll();              // the camera sees every instance of the current unit
    std::string storeBookmark(int n); // camera bookmark n (1..9) of the current unit in the project's settings
    std::string recallBookmark(int n);
    // Overlay and selection lines (world frame, RGBA8) for the frame.
    void overlayLines(std::vector<render::DebugLine>& out) const;
    bool settingsDirty = false; // project settings (bookmarks) changed since the last save

    // ---- gameplay (Gameplay.cpp) ----
    // The project's event graphs (docs/event-graph.md), run inside the World's tick (World::onScriptTick): in Play /
    // Simulate only, as the Edit world does not tick.
    game::graph::GraphRuntime graphRuntime;
    std::vector<render::DebugLine> panelLines; // overlay lines panels add while they draw (this frame only)
    // Script-to-script virtual calls seen while the world ticked (script::Runtime::onCall): (source, target, vt) -> count.
    std::map<std::tuple<int32_t, int32_t, int16_t>, uint64_t> observedCalls;
    void updateGameplay(); // per frame: the tick hook on the current World, the graphs synced from the project
    AudioWorkbench audio; // the Audio panel's sources, preview, sound emitters and play log (AudioWorkbench.cpp)
    FxWorkbench effects;  // the Effects panel's object effects, tweaks and preview (FxWorkbench.cpp)
    AnimWorkbench anim; // the Animation panel's subject, timeline, preview and Lara's transition log (AnimWorkbench.cpp)
    AnimEditor animEdit; // the Animation panel's Edit mode: selection, clipboards, every clip edit (AnimEditor.cpp)
    std::string eventGraphTab; // a request: the Event Graph panel shows this tab ("Authored" | "Level wiring") once
    std::string graphsSource_;            // the project dir + graphsVersion the runtime last took (Gameplay.cpp)
    // The loaded units' script objects for inspection: the World's own once it ticked; before that (a fresh Edit world
    // has none) a preview Runtime made from the same units (setUnits: objects, constructors run, never ticked).
    // `preview` (optional) tells which one.
    const script::Runtime& scriptView(bool* preview = nullptr);
    std::unique_ptr<script::Runtime> scriptPreview_;
    std::pair<const game::World*, uint64_t> previewOf_{nullptr, 0}; // the World and its unitsVersion the preview shows

    // ---- project ----
    std::filesystem::path gameDir;     // --game-dir (projects may not live inside it); empty: unknown
    edit::OriginalUnits originals;     // the game data's own units (validation, effective values), cached
    bool recovered = false;            // documents replaced by their autosaves since the last save: unsaved
    double lastAutosave = 0;           // Notifications::now() of the last autosave (or open)
    bool dragActive = false;           // a Details / gizmo drag is in progress: its merged transaction is still growing
    // A modal question (unsaved changes, recovery, rename, group name); `done` gets the button index pressed (the
    // last = cancel / closed) and the text field's value.
    struct Prompt {
        std::string title, message, text;
        bool input = false;
        std::vector<std::string> buttons;
        std::function<void(EditorContext&, size_t button, const std::string& text)> done;
    };
    std::optional<Prompt> prompt;
    enum class ProjectDialog : uint8_t { None, New, Open, SaveAs };
    ProjectDialog projectDialog = ProjectDialog::None;

    bool dirty() const { return project && (history.dirty() || recovered || settingsDirty); }
    std::string newProject(const std::filesystem::path& dir, std::string name); // "" = created and open
    std::string openProject(const std::filesystem::path& dir);                  // "" = open
    void closeProject();
    bool saveProject(); // false: refused (validation problems, a write error: notified)
    void autosave();
    // Runs `then` now when nothing is unsaved, else asks Save / Don't Save / Cancel first (`what`: "Open Project", ...).
    void confirmDiscard(const std::string& what, std::function<void(EditorContext&)> then);
    // ---- project management (ProjectManagement.cpp; docs/projects.md) ----
    // Save Project As: the project written to `dir` (newProjectProblem's refusals), which becomes the open project.
    std::string saveProjectAs(const std::filesystem::path& dir); // "" = done
    // The recent list without the entries whose project.json is gone; each removed one noted. Returns them.
    std::vector<std::string> pruneRecentProjects();
    // Asks, then empties the unit's level document (one undoable edit; its event graph stays).
    void confirmRevertLevel(const std::string& unit);
    edit::Result revertLevel(const std::string& unit);
    // Asks, then deletes the imported models no document places (edit::unusedModels; not undoable).
    void confirmDeleteUnusedMeshes();
    // Project Settings fields that are not document edits (name, details, start level, game directory binding):
    // applied to the project now and written with the next Save (settingsDirty).
    void editProjectSettings(const std::function<void(edit::Project&)>& change);
    bool startScreen = false; // the start screen (no project at start; File > Start Screen) is shown
    // The window's close button / desktop quit (EditorHooks::closeRequested): true = quit now; false = keep running (the
    // unsaved-changes prompt is up, or another prompt is: answer it first). Counted for the editor test (close.*).
    bool requestClose();
    int closeRequests = 0;
    bool closeAllowed = true; // the last request's answer
    // File > Exit and the window close: quits now when nothing is unsaved, else Save / Don't Save / Cancel. Don't Save
    // drops the edits (discardOnExit: no exit autosave; the project's autosaves removed).
    void confirmExit();
    bool discardOnExit = false;
    // Why an edit command cannot run now ("" = it can): no project, not in Edit mode.
    std::string editBlocked() const;
    // A command's result told to the user (its error, its warnings); returns ok.
    bool report(const edit::Result& r);
    // After History changes: the index and (for data edits) the render scene follow once no drag is open.
    void settle();
    // The meta field of a key in the open project's document (null: none / no project).
    nlohmann::json meta(const edit::Key& k) const;
    std::vector<std::string> recentProjects() const;
    bool levelLoading() const { return reloadAsked_.has_value(); } // a reloadWorld was asked and no new World came yet

    // ---- operations ----
    // Play / Simulate (autosaves first). `from`: the level start, the primary selection's position or the ground below
    // the editor camera ("Play from Here"; HostContext::playFrom). "" = started, else why not (nothing changed).
    std::string play(Mode m, PlayFrom from = PlayFrom::Start);
    // Where `from` puts Lara: (unit, spawn in its frame, world position); the error when there is no such place.
    std::variant<std::tuple<std::string, game::Spawn, glm::vec3>, std::string> playTarget(PlayFrom from) const;
    // Back to Edit: a fresh World as the Edit world was loaded (HostContext::reloadWorld), the editor camera, selection
    // and overrides as they were. `keep`: the selected placed objects' runtime transforms become one undoable edit.
    void stop(bool keep = false);
    // Keep Simulation Changes: the selected intros the run moved (> 1 unit) with their runtime transforms (unit frame).
    std::vector<std::pair<edit::Key, edit::Transform>> runtimeChanges() const;
    // Where intro `uid` is in the running World: an enemy's position, else its script object's origin and rotation.
    std::optional<RuntimePlacement> runtimePlacement(int32_t uid) const;
    // The intros whose runtime placement changed since Play (moved > 1 unit or turned).
    std::vector<int32_t> runtimeMoved() const;
    std::string restart(); // the session again from its start (a fresh World, the same play-from place)
    bool restored() const; // Edit, and the World's stateHash equals the last session's Edit world's
    void togglePause();
    void openLevel(const std::string& unit, std::optional<game::Spawn> spawn = std::nullopt);
    void startChapter(int chapter);
    std::string screenshot(); // the next frame as ou-editor-<frame>.ppm in the project's screenshots/ (else the working directory); its path

    // Rebuilds the instance index when the loaded units changed (in Edit also when script objects, enemies or the
    // scene did; while the world ticks those churn, and the index is only re-read when units load) and drops selected
    // instances that are gone.
    void refreshInstances();
    const edit::Instance* primaryInstance() const;
    std::optional<glm::vec3> position(const edit::Key& k) const; // world; a script object's live origin when it has one
    std::optional<glm::vec3> selectionPosition() const;          // the primary's
    void focusSelection();

    Panel* panel(std::string_view id) const;
    void openLog(Severity s); // the Log panel shown and focused on that severity (the status bar counters)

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
    const game::World* world_ = nullptr; // the World the index and the edit commands were last attached to
    // HostContext::reloadWorld, and the frame it was asked in: a World still the same a frame later did not load (told).
    void reloadWorld(const std::string& unit, std::optional<game::Spawn> spawn, int chapter);
    std::optional<uint64_t> reloadAsked_;
    void worldReplaced();                // a fresh World (Stop, Restart, open level): edits re-attached, Stop's follow-ups
};

} // namespace ou::editor
