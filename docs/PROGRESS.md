# Editor engineering progress report

Persistent log of the editor work (brief rule 26). Newest first within each section. Architecture:
[ARCHITECTURE.md](ARCHITECTURE.md); audit: [AUDIT.md](AUDIT.md).

## Baseline (Phase 0)

* Engine tree: `main` `12632a1` (0.62.2), tag `baseline/pre-editor`; engine-side editor work on branch `int/editor`
  (worktree `openunderworld-work/wt-editor`). No uncommitted work existed on engine `main` when the work started. The editor
  has its own repository (this one) since 2026-12-01; the engine is its `engine` submodule.
* Build: Release, Ninja, GCC 14 — builds clean (417/417 targets).
* Tests (engine ctest, Release, private kwin, scratch XDG dirs, game_vulkan_rt_smoke excluded): **1167 / 1184 pass,
  16 fail, 1 skipped (vulkan_lavapipe)**. The failures pre-date the editor (all in 0.62.2): Game.CameraRestAndPitchReturn,
  Game.CameraSwingsBehindRunningLara, Game.CameraHangYawForceFollowsShimmy, GameReal.RunningJumpReachAndRush,
  GameReal.PillarJumpLeavesASolidShaft, StreamReal.SaveContinuesBitIdentically, game_selftest_ch04_gate_room,
  game_selftest_grapple_swing, game_replay_{valgrind_cog_gem_insert, ballcourt_pole_lever_block,
  ballcourt_calendar_handle_turn, baldrs_plates_gate}, render_golden_cliff_water_{original_vk, enhanced_vk, enhanced_gl},
  protected_camera_input. Editor work is measured against this list: it must not add failures. The user's real save and
  config directories were checked unchanged after the run.

## Milestones

| # | Milestone | State |
|---|---|---|
| 0 | Audit, baseline, architecture | done |
| 1 | Foundation: editor executable, ImGui docking workspace, renderer UI pass, modes | done (2026-12-02) |
| 2 | Essential editing: viewport, camera, selection, gizmos, outliner, details, undo/redo, save/load | done (2026-12-02) |
| 3 | Content management | done (2026-12-03): asset catalog, Content Browser with thumbnails, Asset Inspector, glTF / OBJ / PNG import and export, project meshes |
| 4 | Underworld level editor | done (2026-12-03): placement palette, trigger volumes, organize / clipboard / layers / tags / sets / filters, level list, variants, export / import, measure |
| 5 | Rendering and physics tools | done (2026-12-03): Rendering, Lighting, Environment, Water, Materials, Physics panels, debug views, collision queries and overlays |
| 6 | Gameplay authoring | done (2026-12-03): Interaction, level wiring, authored event graphs (run in the tick), Animation, Audio, Effects |
| 7 | Play in Editor | done (2026-12-03): fresh-World Stop (stateHash equal), play from start / selection / camera, pause / step / time scale, keep simulation changes, runtime panels |
| 8 | Professionalisation | done: performance budgets, `ou-game --project`, install / package, manual, shortcut reference |

## Open items (2026-12-03, after Milestone 8)

1. Memory: one editor running a scenario peaks at 2.5-2.9 GB (the game: 1.63 GB) because scenarios reload Worlds
   (open-level, Play / Stop); the editor's GUI ctest therefore runs with `-j1` on a 30 GB machine.
2. `tools/package.sh` has not been run end to end (only the install smoke test).
3. Event graph state is not part of game saves; Keep Simulation Changes covers placements only (not joint states).
4. Inspection-only areas: animation, sound data and object collision are inspection only (the
   engine has no override path for them); per-unit load / unload is not offered (the World streams around Lara).
5. Paste lands at the camera pivot; align / distribute use object origins, not bounds.

## Log

### 2026-12-02 — Milestone 1 complete

* Engine (`int/editor` 94cb0db): host loop as library `ou_game_app` (`app::gameMain` + `app::EditorHooks`; `ou-game`
  passes no hooks), `ou-game --editor` launch mode, subproject-friendly CMake; renderer native UI pass + `NativeUi`
  handles + queue lock, `FrameOptions::sceneRect`, `Renderer::setMeshTransform` (GL + Vulkan, RT/FSR bookkeeping);
  unit override registry applied inside `parseUnit`, `World::setIntroPlacement`, `World::reenterUnit`. Full engine
  ctest with the override work: 1179/1195, the 16 failures identical to the baseline.
* Editor: `ou-editor` with Dear ImGui 1.93.1-docking through the engine's renderer (GL and Vulkan), Unreal-like docked
  workspace (Viewport driving `sceneRect`, Outliner, Details, World Settings, Content Browser, Log), menus, toolbar
  (Play / Simulate / Pause / Step / Stop, time scale, camera speed), status bar, editor fly / orbit / pan camera, Edit
  mode with the world frozen, Play / Simulate modes with snapshot on Play and restore on Stop; stderr log capture;
  `--editor-test` scenario runner. `ou_edit` data model: instance index over every placed thing, project documents
  (atomic save, validation, migration, autosave/recovery), transaction history, live edit commands, picking.
* Checks: editor ctest 24/24 (13 `ou_edit` incl. real-data, 9 shell unit tests, editor self-test smoke on OpenGL and
  Vulkan).
* Known issues: PIE Stop does not fully restore physics (`save::apply` logs "saved scene not rebuilt alike"); the
  chapter shown after Stop can differ; Vulkan editor frame rate (~20 FPS) far below OpenGL (~140 FPS) in the test
  compositor.

### 2026-12-02 — Milestone 2 complete; work paused at the user's request

* Engine (`int/editor` 4a6c530): PIE isolation — `HostContext::reloadWorld` builds a fresh World (stateHash equal to
  a fresh load over 240 ticks on l2_cliffclimb and l4_ballcourt), `playFrom` places Lara without a load; root cause of
  the old Stop problem: a never-ticked world cannot be captured and applied (no physics scene / script objects yet), so
  `save::apply` of a tick-0 capture rebuilt a different physics scene. Runtime inspection accessors
  (`PlayerDriver::chartState`, `HostContext::fx`). Renderer: `FrameOptions::debugView` (albedo, wireframe, normals,
  depth, AO, lighting, shadows, materials, overdraw; GL and Vulkan match), scene-rect resize rebuilds only the scene
  targets, `Renderer::uiTexture`, off-screen `Renderer::renderPreview`. `rebuildScene` re-decodes unit scenes.
* Editor: modular core (`EditorContext`, one file per panel, `Selection`, `CommandRegistry` + Ctrl+Shift+P palette,
  notifications, preferences); projects (new / open / save / save all / close / recent, autosave + recovery, unsaved
  prompts, refusal inside the game directory); undo / redo + History panel; Outliner and Details on the edit model
  (multi-select, rename, duplicate, delete with script-reference warning, groups, hide, lock, transform / type / flags
  / light / IMF editing); viewport click and box picking, ImGuizmo move / rotate / scale with local / world axes, grid
  / angle / scale / surface snapping, Show overlays, focus / frame all / drop to surface, camera bookmarks.
* Checks after merging everything: editor ctest **37/37** in a private compositor (OpenGL and Vulkan scenarios
  `smoke`, `commands`, `edit_roundtrip`, `viewport_edit`; shell, core and edit unit tests incl. real data). Agent
  engine runs: full engine ctest with the debug-view work 14 failures, all from the 16-test baseline (two baseline
  failures now pass); ou_game_tests / ou_save_tests / 143 replays and self-tests: baseline failures only.
* The Vulkan "20 FPS" was the private compositor's lock screen holding vsync; with `--no-lockscreen` the editor runs at
  60 Hz (vsync) / ~245 FPS (no vsync).

Open items when work resumes:
1. Editor Stop should call `HostContext::reloadWorld(unit, spawn, chapterAtPlay)` instead of `restore`; add a "Play from
   here" command on `playFrom`; assert stateHash equality in a scenario.
2. Physics / collision debug drawing (`physics::Scene::debugInfo` / `debugLines`) — not started.
3. Editor panels for the new engine features: debug-view menu, content-browser thumbnails (`renderPreview`, cached),
   texture viewer (`uiTexture`).
4. The window-close event is handled by the engine before the editor, so it cannot be cancelled (unsaved work is
   autosaved and offered on reopen).
5. Non-move edits reload the unit (~0.5 s each); moves needing a reload defer it to the end of a drag.
6. Milestones 3–8 (content management, level tools, rendering / physics / gameplay / animation / audio / effects
   editors, profiling, packaging).

### 2026-12-03 — Milestone 8, phase 15: workflow and quality

* Workspace layouts (presets Level Design, Lighting & Rendering, Gameplay, Debugging / Profiling, Animation & Audio;
  named saved layouts with docking and open panels; Window > Layouts), Search Everywhere (Ctrl+T / Shift twice:
  commands, panels, levels, instances, assets, preferences, Enter acts), themes (Dark, Light, High Contrast, Slate;
  status colours per theme), File > Recent Levels / Recent Assets, status-bar progress for the catalog header scan,
  palette scan, thumbnails, level previews and the level load (user docs: [workflow.md](workflow.md)).
* UI audit: every disabled control's tooltip now gives its reason; commands without a tooltip got one; hard-coded
  status text colours replaced by theme colours.
* Checks: `editor_selftest_workflow_{opengl,vulkan}` (theme pixels, layout switching and docking restore, search finds
  and acts, recent lists, progress); full editor ctest 118/118 in a private compositor.

### 2026-12-03 — Milestone 8, phase 16: undo and data integrity

* Window close with unsaved changes asks Save / Don't Save / Cancel; Cancel keeps the editor running (engine hook
  `EditorHooks::closeRequested`, opt-in; fixes Milestone 2 known issue 4).
* Format versioning: an explicit migration chain (`projectMigrations` / `documentMigrations`); version 0 = unstamped
  files (a project of plain engine override documents) opens and saves as version 1. A newer file is refused with
  "written by a newer editor" and never overwritten, also when it appears while the project is open.
* Atomic writes check the temp file by reading it back before the rename; the preferences now use the same path.
* Undo labels say what changed: Move / Rotate / Scale / Transform, Group / Ungroup, Rename, Hide / Show, Lock / Unlock,
  layer moves, Place / Assign / Edit / Remove project mesh.
* Checks: `Undo.*` gtests (every command: undo byte-identical to before, redo to after, label), `Edit.MigrationChain*`,
  `Edit.NewerVersion*`, `Edit.WriteAtomic*`; `editor_selftest_close_prompt_{opengl,vulkan}` (synthetic window close),
  `editor_selftest_crash_recovery_{opengl,vulkan}` (run 1 autosaves and dies by SIGKILL, run 2 recovers the edits).

### Milestone 8 — professionalisation, workflow quality, automated testing (phases 15–17)

* Automated testing: `--self-test` alias, conditional expectations (`"if"`), `instances.<Category>` before the first
  tick, `full_workflow` (GL + Vulkan), `editor_play_determinism` (360 ticks equal to `ou-game`), the editor-free game
  link check. `editor_game_project_play`: an editor-made project played by `ou-game --project` matches the editor's
  Play tick for tick (ballcourt, tick 360 `bcc32461861eab53` both; without the project `39c2986a3d7ea1ba`).
* Performance: the Animation preview keeps Lara's meshes and textures on the GPU (`renderPreviewKept`: vertices only per
  pose; Vulkan pipelined, no GPU wait). Measured (1280x720, vsync): OpenGL 60 fps before and after; Vulkan 17.7 → 20.1
  fps, still bound by Dear ImGui's Vulkan backend, which runs `vkQueueWaitIdle` for every texture update (the preview
  image each frame) — open item: show the preview's GPU image directly. The collision overlay is frustum-culled
  (cliffclimb, radius 50000: 40275 → 34464 lines). `idle_budget`: 16.7 ms frames with the core panels open.
* Memory: at the first editor frame `ou-editor` and `ou-game` hold the same 1.43 GB (the editor's startup adds < 1 MB);
  the smoke scenario's peak (2.5–2.9 GB vs the game's 1.63 GB) comes from its reloads (open-level, Play / Stop's fresh
  World: +0.53 GB at the first, kept by the allocator) and panel activity; disabling the asset catalog or thumbnails
  did not lower it measurably. The thumbnail worker no longer piles up decoded scenes (one waits for drawing at most).
* Shipping: `cmake --install` (ou-editor, ou-game, the manual), `tools/package.sh` (tarball + sha256),
  `ou-editor --version`, `--project`, `--list-commands` → docs/shortcuts.md (checked by ctest), docs/README.md manual.

### Animation preview from the GPU (open item 1 closed)

* The Animation panel and the Asset Inspector show the renderer's own preview image (engine `renderPreviewUi`: drawn on
  the GPU and sampled by the UI pass, no readback, no Dear ImGui texture upload; `readPreview` for the tests).
  `anim_preview_perf` (Lara's clip playing, 1920x1080 private KWin, vsync): Vulkan 52.7 ms → 16.9 ms (19.1 → 60.0 fps),
  OpenGL 16.7 ms before and after; its budget is now 25 ms, and it checks the image follows the clip, also after two
  renderer swaps with the preview open. Thumbnails and level previews still read back (they update rarely).

### 2026-12-04 — editor launcher and project browser (after 0.1.0)

* `ou-editor-launcher` (src/launcher, Qt 6 Widgets / Network): Projects (recent list with last-opened time, start level,
  screenshot thumbnail, filter, Open / Browse / Show in File Manager / Locate / Remove), New Project wizard (start level
  from `game::kChapters` named from locals.bin, then the game's unitlist.txt; blank or copied template; made with
  `edit::Project::create`), Game (importer validation, the game launcher's directory offered read only), Editor
  (renderer with the engine's Vulkan 1.3 requirement probed, window, `--layout`, `--theme`), Version (GitHub releases
  API). It starts `ou-editor` as a child, logs to `$XDG_STATE_HOME/openunderworld-editor/logs/`, shows the log tail on
  failure. AppImage default entry and desktop Exec; `editor` still starts ou-editor.
* `ou-editor`: game directory from `--config`, else the launcher's config (passed whole), else the game's config.json
  (read only), else exit 2 naming the launcher; `--project` opens on `settings.startLevel`; `--layout`, `--theme`,
  `--list-layouts`, `--list-themes`. Shared code: `edit::newProjectProblem` / `openProjectProblem` (the ImGui dialog
  and the wizard), `Project::info`, `Project::create(…, templateDir)`, `Preferences::touchProject` (20 recents + times).
* Tests: `editor_launcher_self_test` (offscreen, scratch XDG: config round trip with the game's config untouched,
  project create / template / list / locate / remove / filter, wizard refusals, the ou-editor command line, a real child
  start and its failure report; with OU_GAME_DIR the validation and the 86-entry level list), `editor_no_game_dir`,
  `editor_launcher_open_project` (private KWin, OpenGL: no --game-dir, project start level, layout, theme), install
  smoke with the launcher. Not run end to end: the AppImage build with the launcher (container) and the update check
  against GitHub from the launcher UI.

### 2026-12-05 — project management in the editor

* Project format 2 (`edit::Project::Details`: description, author, notes; migration step 1 -> 2; `openedVersion()`,
  `Project::Info::version`), `Project::saveAs` (newProjectProblem's refusals, saved tree copied, then save there),
  `Document::records()`, `edit::unusedModels` / `removeEntry` (imported models no in-memory document places).
* Editor: start screen (EditorApp::drawStartScreen; pref `/startScreen`; File > Start Screen), Project Settings panel
  (settings applied with Save via `settingsDirty`; binding check; format version; last save; contents with Open /
  undoable Revert per level, graphs, imported meshes with Delete Unused, layers), File > Save Project As… / Show Project
  Folder / Project Settings, Recent Projects pruned of gone folders (`EditorContext::pruneRecentProjects`).
* `Preferences::save` merges the recent-project list: the file is read again and this instance's touch / forget
  operations since its last save are applied to it before the atomic write (launcher and editors no longer overwrite
  each other's list changes).
* Tests: ou_edit_tests `ProjectManage.*` (v1 -> v2 migration, Save As refusals and copy, unused meshes and removal),
  ou_editor_shell_tests `EditorPrefs.RecentProjectsMergeAcrossInstances`, editor scenario `tests/editor/projects.json`
  (GL + VK; test module EditorTestProject.cpp).

### 2026-12-05 — animation editor, AI agent panel, play in the game (merged from three agents)

* **Animation editing** (EdAnimEdit; docs/animation.md): the engine has an opt-in animation override layer
  (`anim::setAnimOverrides`, per object DRM: replaced / added clips, anim patterns, command events) read by every
  consumer of a clip (Lara and her outfits, enemies, script objects, the chart); project section `animations/<object>.json`;
  `World::reloadAnims()` picks edits up in a running world. The Animation panel has an Edit mode (dope sheet, curves,
  pose handles, clip tools, events and patterns, undo), glTF / BVH import with a bone map, glTF export, 20 `anim.*`
  commands, and the event graph node "Play Lara Clip".
* **AI agent** (EdAgent; docs/agent.md): an MCP bridge on a private Unix socket (off until *Agent > Start Session*; token,
  Read only / Ask / Auto), 19 tools over the editor's own commands, steps and probes (screenshots, instance listing,
  project files confined to the project), one undo entry per agent turn, and the AI Agent chat panel with adapters for
  Claude Code, omp, pi and Codex (each run live; a mock agent drives the offline tests). The step vocabulary the agent
  reads is generated from EditorTest.hpp plus every EditorTest*.cpp module's leading comment.
* **Play in game / share** (EdShipOut; docs/play-in-game.md, docs/playing.md, docs/packages.md): Alt+G starts `ou-game
  --project DIR --project-watch`; a save in the editor reloads the running game in place (animations too). Install to
  Game, the game launcher's Projects tab, `ou-game --config` active project, `.ouproject` export / import (`ou-project`
  for a shell). One loader list in the engine (`kSections`, PlayProject.cpp) and one in packages (`kProjectEntries`,
  Package.cpp, now with `animations`).
* Merge fixes: `GameWindowPanel` order 3300 -> 3400 (collided with `AgentPanel`); the game's project reload calls
  `World::reloadAnims()`; `docs/shortcuts.md` and `docs/agent-reference.md` regenerated.
* Branches merged: editor agent/EdAnimEdit, agent/EdAgent, agent/EdShipOut; engine agent/EdAnimEdit-eng,
  agent/EdShipOut-eng (EdAgent needed no engine change).
