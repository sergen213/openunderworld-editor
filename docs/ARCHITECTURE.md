# OpenUnderworld Editor — architecture specification

Status: living document. Progress and milestone state: [PROGRESS.md](PROGRESS.md). Audit inputs (Phase 0) are summarised in
[AUDIT.md](AUDIT.md).

The editor is a development environment for Tomb Raider: Underworld levels built **on the existing engine**: the same
`game::World` (streaming, script runtime, Jolt physics, enemies, player), the same `render::Renderer` backends (OpenGL and
Vulkan, RT, CORTAO / RT AO, Enhanced and Original water), the same SDL3 platform layer. It adds no second renderer, physics
engine, entity system or window layer.

## 0. Repositories

| Repository | Contents | Released as |
|---|---|---|
| `openunderworld` (the game / engine) | Engine libraries, `ou-game`, and engine-side extension points the editor needs (`app::gameMain` + `app::EditorHooks`, renderer `nativeUi` / `sceneRect` / `setMeshTransform`, the unit override registry, runtime placement edits). Listed in its `docs/EDITOR_HOOKS.md`. | The game AppImage |
| `openunderworld-editor` (this) | `ou-editor`, `src/editor` (UI), `src/edit` (editor data model), Dear ImGui, editor tests and docs. Pins the engine as the `engine` submodule. | The editor, separately |

An editor change that needs a new engine capability lands in the engine repository first (as an opt-in extension point
with no effect on the game), then the editor bumps its `engine` submodule. `OU_ENGINE_DIR` builds the editor against any
engine checkout for development.

## 1. Executables and modes

| Binary / mode | What it is |
|---|---|
| `ou-game` | The game. Contains no editor code and no Dear ImGui. Behaviour with no editor is byte-identical to before the editor existed (all replays, goldens, self-tests). |
| `ou-editor` | The editor (this repository): the engine's host loop (`app::gameMain`) with an `app::EditorHooks` implementation (`src/editor`) plugged in. Accepts every `ou-game` flag plus editor flags. |
| `ou-game --editor ...` | Launch mode: execs an `ou-editor` found next to `ou-game` or on `PATH` (same arguments minus `--editor`). Fails with a clear message when the editor is not installed. |
| Editor mode | Default in `ou-editor`. The world is loaded but does not tick; the render camera is the editor camera; input goes to the editor. |
| Play in Editor (PIE) | The world ticks with game input from the viewport; Stop loads a fresh World as the Edit world was loaded (docs/pie.md). |
| Install to Game / Packages | `ProjectShare.cpp` calls the engine's `ou_project` library (installed list under the XDG data home, `.ouproject` zip with manifest and SHA-256, refusals); the active project is the game launcher config's `launcher.active_project` (docs/packages.md). |
| Play in Game Window | The editor starts `ou-game --project DIR --project-watch` as a child process (`GameWindow.cpp`); the game follows the project's saves in place (docs/play-in-game.md). |
| Simulate | The world ticks (physics, scripts, AI) with no player input; editor camera stays free. |
| Headless test | `ou-editor --self-test editor.json`: scripted editor commands with result assertions (see §9). Needs a display (private kwin), as `ou-game --self-test` does. |

### Why one host loop, compiled once

`src/app/game/main.cpp`'s `main()` owns the World, renderer, streamed scene, audio, effects and menus as locals (~2200
lines). Duplicating that for the editor would create a parallel engine. Instead the body becomes
`int ou::app::gameMain(int argc, char** argv, EditorHooks* hooks)` in an object library (`ou_game_app`) linked by both
executables. `ou-game`'s `main` passes `nullptr`; every hook call site is `if (hooks) ...`, so the game path is unchanged.
The hooks interface (`src/app/game/EditorHooks.hpp`) is pure C++ with no ImGui types.

## 2. Layering

```
ou-game ──► ou_game_app ──► ou_game, ou_save, ou_ui, ou_render_gl/vk, ou_audio, ou_fx, ... (engine repository)
ou-editor ─► ou_game_app + ou_editor ──► ou_edit (data model, no UI) + ou_imgui (Dear ImGui docking, SDL3/GL3/Vulkan backends)
```

* `ou_game_app` (engine repo, `src/app/game`): the host loop as a library, `gameMain(argc, argv, hooks)`.
* `ou_edit` (`src/edit`, this repo): editor data model with no UI and no ImGui — instance index, override documents,
  project files, transactions / undo, picking math, validation. Unit-tested with GTest. The runtime part that applies an
  override set to parsed units lives in the engine's `ou_formats` (data only, so a project can also be played by
  `ou-game --project`).
* `ou_editor` (`src/editor`, this repo): panels, viewport tools, gizmos, the `EditorHooks` implementation.
* `ou_imgui` (this repo, `cmake/ImGui.cmake`): Dear ImGui `v1.93.1-docking` (MIT) fetched by CMake `FetchContent` with a
  pinned SHA-256. The game never links it.

### UI framework decision

Dear ImGui (docking branch) was chosen over Qt (already used by `ou-launcher`) because it renders through the engine's own
graphics API and window (SDL3 + the renderer's Vulkan device / GL context), needs no second windowing system, is the
industry standard for in-engine editors, supports docking, persistent layouts (`imgui.ini`) and keyboard navigation. The
system `imgui` package (1.93.0, master branch, no docking, no backends) is not usable. Multi-viewport (OS windows) is off:
the Vulkan backend's present thread (frame generation) owns presentation.

## 3. Renderer integration (src/render)

Additions to `render::Renderer` / `FrameOptions`, all no-ops when unused:

* `Renderer::nativeUi()` — API kind plus the handles a UI library needs (Vulkan instance, physical device, device,
  queue, family, swapchain colour format, image counts). OpenGL: kind only.
* `Renderer::withQueue(fn)` — runs `fn` holding the backend's queue lock (Vulkan texture uploads from the UI library must
  not race the present thread).
* `FrameOptions::nativeUi` — callback that records the app's UI pass last, on top of `ui` and `overlay`, at display
  resolution: Vulkan inside a dynamic rendering of the display image (swapchain format, 1 sample, no depth, load), the
  frame's command buffer passed in; OpenGL with framebuffer 0 bound. Called once per presented image.
* `FrameOptions::sceneRect` — optional sub-rectangle of the window (pixels from the top-left) the 3D scene and its post
  chain draw into, sized to the rectangle (the editor's docked viewport panel). Outside it the frame is cleared; `ui`,
  `overlay` and `nativeUi` still cover the whole window. Unset = the whole window (unchanged behaviour).
* `Renderer::setMeshTransform(meshIndex, mat4)` (M2) — moves an uploaded mesh without re-sending vertices, with the RT
  BLAS/TLAS, bounds, LOD and motion bookkeeping `updateVertices` does.
* Debug views (M5) — `FrameOptions::debugView` (wireframe, normals, depth, AO, albedo, lighting, shadow atlas, material
  ids) as post / pipeline variants that are compiled out of the normal path.

Protected: Original preset output must remain byte-identical; RT AO, CORTAO, water shaders, FSR and frame generation keep
working inside the editor viewport.

## 4. World model for editing (src/edit, src/formats)

### Instance identity

| Thing | Stable key | Source |
|---|---|---|
| Placed instance (intro) | `(unit, uniqueId)` | `formats::Intro::uniqueId` (+0x58) |
| IMF static mesh | `(unit, imfIndex)` + original matrix check | `formats::Unit::imfs` |
| Light | `(unit, lightIndex)` + original values check | `scene::Environment::lights` |
| Portal | `(unit, portalIndex)` | `formats::Unit::portals` |
| Water volume | `(unit, markup uid)` | `collision::Markup` type 10 |
| Editor-created instance | `(unit, uid)` with uid in the editor range (bit `0x10000000`, never retail (<20000) or born (`kBornUidBit`)) | override document |

The **instance index** (`edit::InstanceIndex`) joins the parsed unit records with the runtime stores (script objects,
enemies, breakables, bikes, uber sections, render meshes tagged `@intro <uid>`) so the outliner shows every placed thing,
including scriptless props, markers, dormant and hidden instances, with its type name from `objectlist.txt`.

### Non-destructive data layers

1. Original game data: `BigfileSet` — read only, never written.
2. Project: a directory (git-friendly JSON, one file per unit) chosen by the user, never inside the game directory:
   `project.json` (name, version, game dir, settings), `levels/<unit>.json` (overrides), `assets/` (imported),
   `generated/`, `.cache/`.
3. Overrides (`formats::UnitOverrides`): per intro `{pos, rot, scale, objectId, flags, deleted}`, per IMF / light
   `{matrix | values, original}`, `added: [Intro…]`. Applied right after `formats::parseUnit` by one registry consulted
   by every consumer (`loadUnitData`, `loadLevelScene`, `Runtime::addUnit`, `findWater`, births, enemies), immutable and
   thread-safe (the streamer parses on a worker). An empty registry is the exact original data path.
4. Runtime cache: compiled shaders / pipeline cache (existing `$XDG_CACHE_HOME`).

Edits are stored in the unit frame (intro coordinates), never the world frame (world = unit + `LoadedUnit::offset`).

### Applying an edit live

* Script objects: `script::Runtime::setPlacement(uid, pos, rot)` + a collider-version bump so `World::syncObjects`
  re-runs (hinges keep their angles).
* Render: `Renderer::setMeshTransform` for meshes tagged with the uid (uber sections follow their intro); until then the
  cached unit `SceneData` copy is patched and the streamed scene re-uploaded (keyed meshes are re-placed, not re-sent).
* Create / delete / change type: written into the override document, then the unit is re-entered (`World::enterUnit`
  keeping the editor camera). Delete is a tombstone (`deleted`), never an erase, and warns about script references
  (`script::functionTargets`, `Object::links`).

### Transactions and undo

`edit::History` holds `Transaction{label, vector<Change>}`; a `Change` is a reversible diff of an override document
(before / after JSON for one key). Every editor command (property edit, transform, create, delete, duplicate, rename,
group, asset assignment) produces one transaction; gizmo drags merge into one. Undo / redo re-apply the diff through the
same live-apply path. The history is cleared only on project close; the dirty state is the history position vs the last
save. Labels name what changed ("Move", "Rotate", "Scale", "Transform", "Group ... as", "Assign <asset> to project
mesh", ...); tests/edit/test_undo.cpp runs every command and checks undo gives the project back byte for byte.

### Saving

Atomic writes (temp + fsync + read-back check + rename, previous file kept as `.bak`) for project.json, levels, graphs,
the import registry and the preferences; validated before writing (schema version, ids resolvable, finite numbers, no
retail-id collisions). Versioned: `projectMigrations()` / `documentMigrations()` (edit/Project.cpp) hold the chain;
version 0 is the unstamped form (a project of plain engine override documents). A file of a newer editor is refused on
open and never overwritten by a save. Autosave to `.autosave/` every N minutes and on PIE start; crash recovery offers
the newer autosave on open. The window's close button asks Save / Don't Save / Cancel when there are unsaved changes
(`EditorHooks::closeRequested`).

## 5. Editor application (src/editor)

* `EditorApp` implements `app::EditorHooks`; owns ImGui context, `Workspace` (dock layout, panels, preferences), the
  `EditorCamera`, `Selection`, `edit::History`, the open `Project`.
* Panels are classes with `draw()` and a stable id: Viewport, Outliner, Details, Content Browser, Log, Console, World
  Settings, Rendering, Water, Physics, Animation, Audio, Effects, Profiler, Validation, Event Graph. Each panel reads and
  writes engine state only through `ou_edit` services or the engine's public APIs.
* Command registry (`Command{id, label, shortcut, enabled(), run()}`) used by menus, toolbar, shortcuts and the command
  palette, so every control has one implementation.
* Input routing: SDL events go to ImGui first; events ImGui wants are not passed to the game; in PIE the viewport
  forwards game input when it has focus (relative mouse only then).
* Viewport: `FrameOptions::sceneRect` = the viewport panel's rectangle; perspective fly / orbit camera
  (RMB+WASD, Alt+LMB orbit, MMB pan, wheel zoom, F focus, Home frame all), orthographic top / front / side (M2), gizmos
  (translate / rotate / scale, axis and plane constraints, local / world, grid / angle / scale snapping), selection by CPU
  ray cast against collision + render-mesh triangles, bounds / volumes / lights / markers drawn as `debugLines`.

### Adding a panel / test module / project section

No central list to edit: each lives in its own file and registers itself. CMake globs `src/edit/*.cpp`,
`src/editor/*.cpp`, `src/editor/panels/*.cpp`, `tests/edit/*.cpp`, `tests/test_editor_*.cpp` and `tests/editor/*.json`
(re-run CMake, or let `CONFIGURE_DEPENDS` do it, after adding a file). `ou_editor` is an OBJECT library so the
registrars in otherwise unreferenced files reach the executables.

* **Panel**: a `Panel` subclass in `src/editor/panels/XPanel.cpp` ending with `OU_EDITOR_PANEL(XPanel, order);`
  (Panel.hpp). `order` places it in the Window menu: the existing panels use 100, 200, … 3100; pick an unused value
  between or after them. `Registries.PanelsInWindowMenuOrder` (tests/test_editor_shell.cpp) checks the existing ones
  stay registered and in order.
* **Editor-test module** (TestModule.hpp): in the area's `EditorTest<Area>.cpp`, static `step` / `probe` functions
  (nullopt: not one of mine), an optional `check` of step arguments for `EditorTest::parse`, and
  `const TestModuleRegistration kXTests{{.name, .order, .steps = {"do" names}, .step, .probe, .check}};`. EditorApp
  tries its core steps / probes, then the modules by ascending order (first answer wins). Document the steps and probes
  in EditorTest.hpp; `Registries.TestModulesInDispatchOrder` checks no step name is claimed twice. Registering a panel or
  a module with an order already taken aborts at startup.
* **Project section**: one row in `Document::kSections` (src/edit/Project.hpp): `{"name"}` for an object keyed by string,
  `Kind::UidArray` for records written as a uid-ordered array, `engine = false` for editor-only data (written beside
  the engine part, never given to `formats::overridesFromJson`). Construction, `empty()`, the engine part, the file and
  `fromJson`, and `Commands::replaceDocument` all iterate the table. An engine section also needs the engine's
  `formats::overridesFromJson` to read it.

## 6. Play in Editor

The Edit world is a fresh load (opening a level makes a new World through `HostContext::reloadWorld`; Edit never
ticks). Play records its unit, spawn, chapter, `World::stateHash()`, the editor camera, selection and the placed
things' runtime placement, optionally moves Lara (`HostContext::playFrom`: the selection, the ground below the editor
camera), and routes game input from the viewport; the world ticks with the normal loop (audio, fx, script). Pause stops
ticks; Step runs one tick; time scale (0.1 - 4) scales the `dt` fed to `FrameClock`; Restart reloads and places Lara
again. Stop: `HostContext::reloadWorld(unit, spawn, chapter)`, so the new World's `stateHash()` equals the one before
Play (asserted by `tests/editor/pie.json`); when the new World appears (`EditorContext::worldReplaced`) the edit
commands re-attach to it and the selection comes back; the editor camera is restored at once. Runtime changes are never
written to the project unless the user picks "Stop and Keep Simulation Changes": the selected intros' runtime origin /
rotation (enemies: position) become one undoable `setTransform`. User documentation: docs/pie.md.

## 7. Debugging and profiling

Log panel (captures stderr lines of the process, severity by prefix, search, filter), console (registered commands), CPU
profiler (`World::tickTimes`, frame timings), renderer stats (`RtStatus`, resident counts, upscaler summary), physics
stats (`Scene::bodyCount/activeBodyCount`, Jolt debug lines via a `physics::Scene::debugLines` added inside
`Physics.cpp` so Jolt stays private), fx counts, script events and failures, validation reports.

## 8. Rendering, lighting, water, AO, physics, gameplay, animation, audio, effects tools

Each tool panel edits the real settings / data the engine consumes (`config::GraphicsConfig` through the existing apply
path, `FrameOptions` fields, unit environment overrides, water volume markup overrides, object physics inspection,
script object state, `anim` sampling on copies, `fx::Library` definitions). Where the original format cannot express a
change, the tool says so and stores it as a documented override — never pretends.

Event graph: the original logic is SCMD bytecode; the editor shows the real wiring (instance links, vtable events,
messages) read-only, and authored graphs run in a documented extension layer (`edit::GraphRuntime`) ticked after
`script::Runtime::tick`, acting through `Runtime::call`, `sendMessage`, `World::sendUberCommand`, `birth`, `setHidden`.

## 9. Testing

`ou-editor --self-test FILE.json` runs editor commands (`open-level`, `select`, `set-transform`, `set-property`,
`duplicate`, `create`, `delete`, `undo`, `redo`, `save`, `reload`, `play`, `stop`, ...) and assertions on the resulting
engine state, project files and rendered frames (`expect` probes like the game self-test). ctest `editor_selftest_*`
run with absolute scratch `XDG_DATA_HOME` / `XDG_CONFIG_HOME` and a scratch project directory, never the user's dirs or
the game directory. `ou_edit` has GTest unit tests (overrides round-trip, undo/redo, migration, uid allocation, picking).

`ou-editor --self-test` is the editor scenario (alias `--editor-test`; `ou-game --editor --self-test` forwards to it), not
ou-game's gameplay self-test. `tests/editor/full_workflow.json` runs the brief's whole sequence in one session (project,
level, outliner counts, select / transform / property / duplicate / create / delete / undo / redo, save, saved JSON,
reload, content preview, viewport pixels, Play / Pause / Step / Stop restore, Simulate physics, water debug view, AO off /
CORTAO / RT, the other renderer); an expectation with `"if": "<probe>"` is checked only where that probe is true
(`rt.supported`). Protected-system checks from the editor side: `editor_play_determinism` runs the engine's ballcourt
lever input script through `ou-game` and through `ou-editor`'s Play with `OU_STATE_HASH_LOG` (engine
docs/EDITOR_HOOKS.md) and requires the same `World::stateHash` for each of the first 360 ticks;
`editor_game_links_no_editor` checks `ou-game` holds no Dear ImGui / `ou::editor` / `ou::edit` symbol. `editor_game_project_play`
has `tests/project_play/make_project.json` author and save a ballcourt project (an intro raised, an event graph moving an
object), then runs the same lever script through `ou-game` without it, `ou-game --project` and `ou-editor --project`'s
Play: the project must change the stateHash and the standalone game must match the editor tick for tick. Budgets:
`idle_budget` (core panels open, frame time and the frustum-culled collision overlay) and `anim_preview_perf` (a clip
playing in the Animation preview, which the UI pass samples from the GPU: `UiImage`, engine `renderPreviewUi`) assert
`frameMs.sinceMark`. Packaging: `editor_install_smoke` installs the build into
the build tree and runs the installed `ou-editor --version`; `editor_version`; `editor_shortcuts_doc` requires
docs/shortcuts.md to equal `ou-editor --list-commands`.

## 10. Rules

The absolute development rules of the editor brief apply: no engine replacement, protected systems untouched (SDL3,
Jolt, water shaders, RT AO, CORTAO, lighting, reflections), original files never written, no invented formats, no
decorative controls — a control that cannot work is absent or disabled with the reason in its tooltip.
