// ou-editor --self-test FILE.json (alias --editor-test; `ou-game --editor --self-test` reaches it too): editor commands
// run frame by frame against the live engine, with expectations on
// probe values; exit 0 every expectation held, 1 one failed (or a command failed / the run timed out), 2 malformed
// scenario, 77 no display (as ou-game --self-test; docs/SELFTEST.md).
//
//   {"version": 1, "name": "...", "maxFrames": 3600, "steps": [
//     {"do": "open-level", "unit": "l2_cliffclimb", "spawn": [x, y, z, yawDeg]},   spawn optional (unit frame)
//     {"do": "wait-frames", "frames": 30},
//     {"do": "wait-until", "probe": "agent.chat.status", "eq": "idle", "frames": 600} (eq / ne / min / max; fails when it never holds)
//     {"do": "set-camera", "position": [x, y, z], "target": [x, y, z]},
//     {"do": "select-uid", "uid": 1234, "toggle": true},                             toggle optional (Ctrl+click)
//     {"do": "command", "id": "play.simulate"},                                       a registered command, as a menu runs it
//     {"do": "key", "key": "Ctrl+Shift+P"},                                           a key chord as SDL events
//   Projects and edits (EditorTestEdit.cpp; paths relative to the working directory):
//     {"do": "new-project", "path": "proj", "name": "N"} | {"do": "open-project", "path": "proj", "discard": false} |
//     {"do": "close-project", "discard": false} | {"do": "save-project"} | {"do": "reload"} (the current unit again),
//   Project management (EditorTestProject.cpp): {"do": "save-project-as", "path": "copy"},
//     {"do": "project-settings", "name"?, "description"?, "author"?, "notes"?, "startLevel"?, "bindGameDir"?: true},
//     {"do": "revert-level", "unit": "..."} (opens the confirmation prompt) | {"do": "delete-unused-meshes"} (its prompt) |
//     {"do": "add-recent", "path": "p"} (the recent-project list, as an open does) | {"do": "prune-recent"},
//     {"do": "select-key", "key": "l2_cliffclimb/intro:3831", "toggle": false},
//     {"do": "set-transform", "offset": [x, y, z] | "position": [...] | "rotation": [deg...] | "scale": [...]},  selection
//     {"do": "set-property", "field": "objectId", "value": 12} (primary) | {"do": "set-meta", "field": "label", "value": "x"},
//     {"do": "create", "objectId": 12, "position": [x, y, z], "unit": "..."} (unit frame; selects it),
//     {"do": "duplicate"} | {"do": "delete"} | {"do": "undo"} | {"do": "redo"}     the registered commands
//   Viewport (fractions of the viewport rectangle, 0..1 from its top-left; "mod": "shift" adds, "ctrl" toggles):
//     {"do": "tool", "tool": "select|move|rotate|scale"} | {"do": "set-view", "local": true, "snapGrid": true, "grid": 100, ...},
//     {"do": "click", "at": [0.5, 0.5] | "key": "unit/intro:12", "mod": ""}  (picking; nothing there clears),
//     {"do": "box", "from": [fx, fy], "to": [fx, fy], "add": false},
//     {"do": "gizmo", "translate": [x, y, z] | "rotate": [deg...] | "scale": [...], "steps": 1}  a gizmo drag over `steps`
//       frames in the gizmo's axes (local / world per the toolbar), about the selection pivot: one merged transaction,
//     {"do": "surface", "at": [fx, fy]} (a surface-snapped move released there) | {"do": "drop-to-surface"},
//     {"do": "frame-all"} | {"do": "focus"} | {"do": "clear-selection"} | {"do": "bookmark", "store": 1 | "recall": 1}
//     {"do": "toggle-panel", "panel": "Log", "open": false},                         open optional (= toggle)
//     {"do": "play"} | {"do": "simulate"} | {"do": "pause"} | {"do": "step"} | {"do": "stop"},
//   Play in Editor (EditorTestPie.cpp): {"do": "play", "from": "start|selection|camera"} | {"do": "stop", "keep": true}
//     (Stop and Keep Simulation Changes) | {"do": "restart"} | {"do": "time-scale", "scale": 0.25};
//     probes world.stateHash (hex), pie.editHash (the last session's Edit world), pie.restored (Edit and equal),
//     pie.session, timeScale, pie.tickRate (ticks per wall second since the mark), player.x|y|z, player.fromDistance
//     (Lara to the play-from place, horizontal; -1 none), pie.moved / pie.movedUids (script objects moved since Play),
//     pie.runtimeChanges (what Stop and Keep applies), screenshot.exists, screenshot.inProject.
//   Runtime panels: {"do": "runtime-select", "uid": N} (a runtime row clicked) | {"do": "trace", "on": true} (call trace);
//     probes runtime.events / runtime.eventKinds / runtime.samples / runtime.calls / runtime.tracing (RuntimeLog),
//     player.state / player.clip / player.health, gameCamera.mode / gameCamera.distance, physics.bodies / physics.active,
//     enemies.alive, enemies (uids).
//     {"do": "mark"},                                       ticks.sinceMark and scene.sinceMark (scene uploads) count from here;
//                                                           frameMs.sinceMark: mean wall ms per editor frame since it
//     {"do": "screenshot", "path": "out.ppm"},
//   Rendering (EditorTestRender.cpp; the Rendering panel's and the View Mode menu's functions):
//     {"do": "graphics", "set": {"--rt": "full", "--shafts": "default", ...}, "renderer": "opengl|vulkan|other"} (either key),
//     {"do": "revert-graphics"} | {"do": "brightness", "value": 1.5} | {"do": "view-mode", "mode": "wireframe", "depthRange": 4000},
//     {"do": "time-of-day", "hours": 18} (the cycle's clock) | {"do": "show-overlays", "collision": true, "markup": true, "radius": 3000},
//   Lighting (EditorTestRender.cpp; the Lighting / Environment panels' functions, Lighting.hpp):
//     {"do": "select-light", "index": 3 | "pick": "brightest"} (current unit; selected and focused),
//     {"do": "light-preview", "off": true | "solo": true | "clear": true} (primary light; editor-only),
//     {"do": "set-light", "field": "radius", "value": 800} (primary light's override, "values/<field>"),
//     {"do": "set-environment", "field": "fogFar", "value": 4000} | {"do": "set-environment", "reset": true} (current unit),
//     {"do": "environment-preview", "field": "fogFar", "value": 4000} | {..., "clear": true} (a panel drag) |
//     {"do": "light-shapes", "mode": "off|selected|all"},
//   Water / Materials (EditorTestWater.cpp; Water.hpp, Materials.hpp):
//     {"do": "select-water", "index": 0, "focus": false} | {"do": "set-water", "field": "depth", "value": 300} | {"do": "set-water", "surface": 900} |
//     {"do": "set-water", "reset": true} | {"do": "water-shapes", "mode": "all"} | {"do": "water-debug", "view": 1..6 | 0},
//     {"do": "select-material", "index": 3 | "pick": "textured"} | {"do": "validate-shader", "stage": "pixel|vertex"},
//   Physics (EditorTestPhysics.cpp; Physics.hpp):
//     {"do": "physics-overlays", "shapes": true, "contacts": true, ...} (Show menu > Physics keys; "all": true|false),
//     {"do": "physics-query", "tool": "ray|sphere|capsule|overlap|ground|off", "at": [fx, fy] (viewport fraction; a click),
//      "radius": 79, "height": 512, "mask": "solid|camera|sight|terrain"} | {"do": "select-body", "index": 0, "kind": "loose"},
//     {"do": "terrain-group", "model": 3 | "pick": "hit|picked", "unit": "...", "enabled": false | null} ("hit": the last query's
//      group, "picked": the last step's) | {"do": "terrain-group", "aim": n} (the camera faces the n-th toggleable group),
//     {"do": "mouse", "to": "viewport" | [fx, fy] | "gizmo-x" (with "pixels": 40 from its centre along
//      that gizmo axis on screen, or "along": 40 from the mouse)} | {"do": "mouse", "button": "right", "down": true} | {"do": "mouse", "dx": 10,
//      "dy": 0} | {"do": "mouse", "wheel": 1},                                       SDL events, as a user's

//   Content Browser (EditorTestContent.cpp; assets by catalog id: "pc-w\\lara.drm", "texture:1234", "project:assets/x"):
//     {"do": "content-wait"} (the whole header scan) | {"do": "content-wait", "asset": id} (that DRM's header),
//     {"do": "content-browse", "folder": "Objects", "search": "lara", "kinds": ["Object"], "sort": "name|kind|size|uses",
//      "grid": true, "tile": 96}, {"do": "content-select", "asset": id}, {"do": "content-thumbnail", "asset": id} (made now),
//     {"do": "content-place" | "content-open" | "content-favourite" ("on") | "content-delete" ("force"), "asset": id},
//     {"do": "content-rename", "asset": id, "name": "n", "force": false}, {"do": "content-write", "path": "assets/a.txt",
//      "text": "..."} (a project file), {"do": "content-refresh"} (the project's files listed again),
//     {"do": "content-inspect", "asset": id} (into the Asset Inspector), {"do": "content-view", "tab": "Preview", "mesh": -1,
//      "yawDeg": 60, "pitchDeg": -20, "zoom": 1.5, "albedo" | "wireframe" | "normals" | "tangents" | "bones" | "collision" |
//      "bounds" | "gpu": true, "bone": 3, "texture": <section id>, "mip": 0, "channels": 0..5, "zoomTexture": 1},
//     Import / export (into the open project): {"do": "content-import", "file": "path" (cwd-relative), "name"?, "scale"?,
//      "yUp"?}, {"do": "content-reimport", "key": "generated/meshes/n"}, {"do": "content-place-model", "key": k,
//      "position"? [unit frame; default the camera pivot], "collide": false, "scale": 1}, {"do": "content-set-mesh", "uid": n,
//      "record": {...} | null}, {"do": "content-export", "texture"?: index in the inspected asset, "mip"?} (the inspected asset),
//     Level tools (LevelTools.cpp): {"do": "palette-wait"}, {"do": "palette-place" | "palette-arm", "name" | "objectId" |
//      "category" (+ "mode": "copy|blank"), "at": [fx, fy] | "position" [world] | "atPlayer" [offset], "yawDeg"},
//      {"do": "set-trigger", "half" | "radius" | "type" | "reset"}, {"do": "trigger-handle", "press" | "along" | "release"};
//     Organize (Organize.cpp): {"do": "copy"}, {"do": "paste", "position"? [world; default the camera pivot]},
//      {"do": "clipboard-text", "text"}, {"do": "replace", "name" | "objectId"}, {"do": "arrange", "op":
//      "align|distribute|mirror|randomise", "axis": 0..2, "to": "min|centre|max", "seed", "rotationDeg": [3], "scale": [2]},
//      {"do": "layer", "name", "hidden"?, "locked"?, "assign"?, "select"?, "remove"?}, {"do": "tag", "add" | "remove" |
//      "select": tag}, {"do": "selection-set", "save" | "restore" | "remove": name}, {"do": "outliner-filter", "reset"?,
//      "load"?, "set"? {Filter fields}, "save"?}, {"do": "section-open", "unit" | "neighbourOf" + "index"},
//     Levels (Levels.cpp): {"do": "measure", "on"?, "clear"?, "point"? [world]}, {"do": "bounds", "on"}, {"do": "level-preview"},
//      {"do": "level-select", "unit"}, {"do": "level-variant", "save" (+ "unit") | "load" | "remove": name},
//      {"do": "level-export", "path", "unit"?}, {"do": "level-import", "path"}, {"do": "level-notes", "unit", "text"},
//     Workflow (EditorTestWorkflow.cpp): {"do": "layout", "preset": "debugging" | "save": name | "load": name | "delete": name},
//      {"do": "search", "query": "text", "kind"?: "Command|Panel|Level|Instance|Asset|Preference", "act"?: n} (Search
//      Everywhere's results; act: the n-th result (of that kind) as Enter does); themes are the "view.theme-<id>" commands.
//     Integrity (EditorTestIntegrity.cpp): {"do": "prompt", "button": "Cancel", "text"?} (the open prompt's button),
//      {"do": "quit-event"} (an SDL_EVENT_QUIT, as the window's close button), {"do": "autosave"}, {"do": "crash"}
//      (SIGKILL: the run ends with no shutdown; the crash-recovery test's first half).
//     A step with "fails": true must be refused.
//     {"expect": "mode", "eq": "edit"},                                               eq / ne / min / max
//     {"expect": "rt.ao", "eq": 2, "if": "rt.supported"},       checked only where the "if" probe reads true (else skipped)
//   ]}
//
// Probes: mode (edit | play | simulate), paused, unit, loadedUnits, selection (primary uid, -1 none), selection.count,
// selection.distance (editor camera to the primary, -1 none),
// palette (open), fps, panel.<Name>, frames
// (editor frames drawn), ticks, ticks.sinceMark, ticks.sincePlay (0 after Stop restored the world), sceneMeshes, camera.x / camera.y / camera.z / camera.yawDeg / camera.speed, viewport.width / height.
// Viewport probes: tool, gizmo (one is drawn), overlayLines, pick (what a click at the viewport centre meets:
// "unit/kind:id", "surface", "none"), selection.key, selection.rotation.x|y|z (deg) / selection.scale.x|y|z.
// Project probes: hiddenMeshes (meshes drawn at opacity 0: editor-hidden instances), project.open, project.dirty, project.name, project.problems (validation problems of the documents),
// project.description|author|notes|startLevel|dir|version (opened format)|gameDirMatches, project.levels ([unit...]),
// level.<unit>.records|unsaved, recent.projects (the list, absolute dirs) / recent.names (their directory names),
// recent.pruned (the directory names the last prune-recent removed),
// startScreen (shown), project.unusedMeshes ([key...]),
// history.size / history.position, instances.count, instances.<Category> (the outliner's count: Trigger, Door, Prop, ...;
// before the first tick from the script preview), selection.uid, selection.local.x|y|z (the primary's unit-frame
// position in the project), instance.<unit/kind:id>.exists | .x|y|z (index world position) | .objectId | .category, world.object.<uid>.x|y|z
// (the live script object), saved.<unit>.added, saved.<unit>.intro.<uid>.x|y|z|deleted|objectId (formats::loadOverrides
// of the saved levels/).
// Content probes: content.headers (DRM headers read), content.scanning, content.shown (the browser's listing),
// content.count.<Kind>, content.thumbnails.rendered / cacheHits, content.favourites, content.recent.first, and
// asset|<id>|exists | kind | folder | size | objectId | archive | deps | sections | dep.<name> | dependents |
// references (instances in the loaded units) | projectRefs | favourite | selected | thumbnail.lit (pixels unlike the
// corner in the last content-thumbnail) | thumbnail.cached. Asset Inspector: content.inspect.asset | meshes | vertices |
// triangles | skinnedMeshes | textures | bones | prims | issues[.degenerate|.nonFinite|.unused|.badIndices] | previews |
// preview.lit | overlayLines | uvTriangles | texture.id | texture.width | texture.height | texture.mips | texture.gpu |
// texture.distinct. Import / export: content.import.file | key | vertices | triangles | submeshes | textures | warnings,
// content.export.files | meshes | triangles | textures | joints, content.registry.count, content.registry.<key>|history | kind |
// sha256 | products | productsExist, content.projectMeshes (scene meshes tagged " @project "), content.placedMeshes (the
// current unit's placements), content.ground|x|y|z (world collision under that point: hit z or null),
// content.ppm|file|r,g,b|tol (pixels of a P6 PPM within tol of that colour).
// Level tools: palette.ready|types|units|errors|armed|count.<Category>|type.<name>.<field>, trigger.handles,
// trigger.<field>, trigger.events|entered|inside|live.<uid|sel>..., level.enemy|object|meshes.<uid|sel>,
// savedTrigger:<unit>:<uid|sel>:<pointer>. Organize: clipboard.items, outliner.matches, outliner.filter, layers.count,
// selectionSets.count, selectionSet.<name>, sections.units, sections.<unit>.portals, org.sorted.<position|rotation|scale>.<axis>
// (the selection's, sorted), org.<position|rotation|scale>.<i>.<axis>, org.<objectId|type|layer|tags|hidden|locked>.<i>
// (the i-th selected key).
// Levels: levels.count, levels.<unit>.<bytes|chapter|chapterStart|intros|imfs|lights|portals|types|neighbours|notes>,
// preview.busy, preview.texture, preview.<unit>.<exists|width|height|lit>, variants.count,
// levelfile:<path>:<json pointer>[:size] (project-relative), measure.<on|points|distance|height|horizontal|slope|angle>,
// bounds.lines, bounds.size.<axis> (the primary's).
// Workflow: layout.current ("default", a preset id, "user:<name>"), layout.docked:<panel>, layouts.saved, theme,
// search.open, search.results, search.first[.<Kind>], search.kinds, recent.levels, recent.assets, progress.tasks,
// progress.seen:<label prefix> (shown since start), ui.mean:<ppm> (luminance 0..255 outside the viewport: the UI).
// Integrity: prompt.title, prompt.buttons (null: none open), close.requests / close.allowed (the window close's count and
// its last answer), project.recoverable (units with a newer autosave).
// Any step with "fails": true must be refused (its error is the pass). Each step takes one frame; wait-frames N takes N.
// Rendering probes: graphics.<flag without "--"> (the config value: "full", "default", ...), gfx.rt|ao|water|msaa|fsr|
// timeOfDay|brightness (resolved), renderer, renderer.initial, rt.supported, rt.activeAsSupported, rt.ao, fsr.supported,
// viewMode, viewMode.supported.<name>, tod.hours, overlay.collision|markup (lines), prefs:<json pointer>,
// image.mean:<ppm> (viewport luminance 0..255), image.diff:<a.ppm>,<b.ppm> (viewport mean abs difference 0..255).
// Lighting probes: lights.count|off|shapeLines, light.<pointer> (primary light: radius, color/0, lit, fadeRange, off,
// flickerTable), env.<pointer> (current unit: fogFar, sunColor/0, pssmSplits/0), look.<pointer> (the last frame's unit
// look), savedEnv:<unit>:<pointer> (the saved project's environment override).
// Water probes: water.count|shapeLines|debug, water.<surface|bottom|half/N|waves|flow|overridden|value/<ptr>|original/<ptr>|saved/<ptr>>
// (primary volume; saved: the saved project's override). Material probes: materials.count|translatedPs, material.id|images,
// material.<vs|ps>.<translated|glslLength|disassemblyLength|validation> (selected material).
// Physics probes: physics.bodies|awake|rows|asleep|kinds.<kind>|layers|lines|contacts|recorded|stepMs, body.<kind|uid|
// object|mass|asleep|speed|prims|dataMass> (the inspected body), query.<hit|x|y|z|nz|unit|group|model|owner|material|mask|
// overlaps|jolt|picked> (the last query; jolt: distance of Jolt's hit from it; picked: it met terrain.picked's group), terrain.groups|disabled (loaded units),
// terrain.disabledLines (Show > Collision's red lines in its radius),
// terrain.enabled.<unit>.<model>, terrain.saved.<unit>.<model> (the saved project's override, null none),
// terrain.picked.enabled|saved (the last terrain-group step's group).
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace ou::editor {

class EditorTest {
public:
    // What the editor provides: a probe's current value (nullopt: unknown probe) and a command's execution ("" = done).
    struct Host {
        virtual ~Host() = default;
        virtual std::optional<nlohmann::json> probe(const std::string& name) = 0;
        virtual std::string run(const nlohmann::json& step) = 0;
    };

    static EditorTest load(const std::filesystem::path& file); // throws std::runtime_error: malformed
    static EditorTest parse(const nlohmann::json& j);          // throws std::runtime_error: malformed

    // Once per drawn editor frame. Returns true when the scenario is over (passed, failed or timed out).
    bool frame(Host& host);
    bool done() const { return done_; }
    bool passed() const { return done_ && failures_.empty(); }
    // The run is ending (the loop quit) right after the last step ran (a step that quits, e.g. a prompt's "Don't Save"):
    // the scenario is over. Returns done().
    bool endedByQuit() { return done_ = done_ || (next_ == steps_.size() && waiting_ == 0 && !until_); }
    const std::vector<std::string>& failures() const { return failures_; }
    const std::string& name() const { return name_; }

private:
    std::string name_;
    std::vector<nlohmann::json> steps_;
    size_t next_ = 0;
    int waiting_ = 0, frames_ = 0, maxFrames_ = 3600;
    const nlohmann::json* until_ = nullptr; // the running wait-until step
    int untilLeft_ = 0;
    bool done_ = false;
    std::vector<std::string> failures_;
};

// One expectation: `expected` holds one of eq / ne / min / max. "" = holds, else why not.
std::string checkExpectation(const nlohmann::json& expected, const nlohmann::json& value);

} // namespace ou::editor
