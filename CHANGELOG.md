# Changelog

## Unreleased

* **Agent finds objects**: new tools `editor_list_instances` (filter by unit, name, objectId, category, selection, layer, tag, or distance from a point / the camera; paged, 200 max) and `editor_instance_info` (the Details values of one object). Shift+Esc now stops the agent while the chat box has the keyboard. New test: `agent_idle_budget` (panel open, streaming reply).
* **Agent bridge** (docs/agent.md): an AI agent CLI (Claude Code, omp, codex) can drive the open editor over MCP. Off until
  *Agent > Start Session*: a private Unix socket (`$XDG_RUNTIME_DIR/ou-editor`, 0600, same user only, never TCP) with a
  random per-session token, and `ou-editor --agent-bridge-stdio` as the MCP server command the CLI launches. 19 tools run
  the editor's own commands, test steps and probes on the main thread (`editor_step`, `editor_run_command`,
  `editor_probe`, `editor_describe_state`, `viewport_screenshot` as an MCP image, `log_tail`, `list_levels`, `open_level`,
  `project_files` confined to the project folder, undo / redo, Play controls). Permission modes Read only / Ask (default) /
  Auto; saving, closing or opening a project and overwriting files always ask. Everything one agent turn changes is one
  undo entry "Agent: <first words>". Stop, Pause, per-turn and per-minute call limits (`/agent/*` preferences).
* **AI Agent panel** (Window > AI Agent, *AI Assist* layout, Agent menu; docs/agent.md): chat with an agent CLI inside the editor.
  Streamed answers, a card per tool call with screenshot thumbnails, the permission question inline, Attach viewport (the
  screenshot and selection travel with the message), Looks right / Undo that / Try again, Stop / Pause / New chat, a status
  line, a first-run consent dialog. The chat is saved per project (`.oueditor/agent-chat.json`, text only). Works with Claude
  Code, omp, pi and Codex (installed / logged-in state shown in Settings, model passed through, each CLI's own login, its
  own settings never modified; one adapter file each), any other CLI by command + arguments, and a mock agent for the tests.
  Editor tools only by default, Full access is an opt-in. The CLI runs in its own process group, killed with the editor, with a filtered environment (no
  stored keys). The agent's briefing and `ou-editor://reference` / docs/agent-reference.md (`ou-editor --agent-reference`) are
  generated from the editor's own step vocabulary. Editor-test `wait-until` step.
* `History::collapse` (one named entry for many steps).

## 0.2.0 — 2026-12-04

* **Editor launcher** (`ou-editor-launcher`, Qt 6), the AppImage's and the desktop entry's default: a project browser
  (recent projects with last-opened time, start level and screenshot thumbnail; filter; Open, Browse, Show in File
  Manager, Locate for moved projects, Remove from List), a New Project wizard (name, location, start level from the
  game's chapters and unit list, blank or copied from another project), the game directory with the engine's importer
  validation (the game launcher's directory offered, its config only read), editor settings (renderer with a Vulkan
  availability check, window size, fullscreen, vsync, default layout, theme) and a version page with a GitHub release
  check. It starts `ou-editor` as a child process and shows the end of its log when it fails.
  `OpenUnderworldEditor.AppImage editor ...` starts the editor directly as before.
* `ou-editor` without `--game-dir` uses the launcher's configuration (else the game launcher's game directory) instead
  of failing, and says how to set one when there is none. New flags: `--layout PRESET`, `--theme ID`,
  `--list-layouts`, `--list-themes`.
* Projects: `settings.startLevel` in `project.json` (compatible: older projects open on chapter 0's unit as before);
  `ou-editor --project DIR` opens on it. The recent-projects list keeps 20 entries and when each was opened.
* Project format 2: `description`, `author` and `notes` in `project.json` (version-1 projects migrate on open and are
  written as version 2 by the next save; editor 0.1.0 then refuses to overwrite them).
* Project management in the editor: a start screen when started without a project (recent projects, New, Open,
  Continue Without Project; Show at startup; File > Start Screen), File > Project Settings (name, description, author,
  notes, start level, game directory binding, format version, last save; the contents: level documents with override
  count, unsaved state and validation problems, Open and an undoable Revert per level, event graphs, imported meshes
  with Delete Unused Meshes, layers), File > Save Project As… (duplicate to a new folder), Show Project Folder. Recent
  Projects drops entries whose folder is gone, with a note.
* The recent-project list is merged on every save, so the launcher and running editors keep each other's changes
  (before, an editor exiting overwrote a removal made in the launcher meanwhile).
* Delete Unused Meshes counts placements in saved level variants too (an unreadable variant keeps every mesh).

## 0.1.0 — 2026-12-04 (first release, experimental)

First public release of the OpenUnderworld Editor, built on the OpenUnderworld engine (`engine` submodule, branch
`int/editor`). Needs your own copy of Tomb Raider: Underworld; no game data is included.

* Workspace: dockable panels, five layout presets and saved layouts, Search Everywhere (Ctrl+T or Shift twice), four
  themes, recent levels and assets and a generated shortcut reference.
* Editing: viewport camera (fly, orbit, top / front / side), selection and picking, move / rotate / scale gizmos with
  snapping, Outliner and Details on the level's real instances, undo / redo for every edit (labelled per edit).
* Projects: edits are non-destructive overrides in a project folder; atomic, verified saves; format versioning with
  migrations; autosave and crash recovery; a Save / Don't Save / Cancel prompt on close.
* Content: catalog of the game's assets with thumbnails, Asset Inspector, glTF / OBJ / PNG import and export, project
  meshes.
* Level tools: placement palette of the game's object types, trigger volumes, arrange / clipboard / layers / tags /
  sets / filters, level list and variants, measure and bounds.
* Rendering and physics: Rendering, Lighting, Environment, Water and Materials panels on the engine's OpenGL and
  Vulkan (ray tracing) renderers; Physics panel with collision queries and overlays.
* Gameplay: interaction, level wiring, event graphs that run in Play and in `ou-game --project`, animation, audio and
  effects inspectors.
* Play in Editor: play from the start, the selection or the camera; Simulate; pause, step and time scale; Stop restores
  a fresh World (same state hash as the game).
* `ou-game --project DIR` plays an editor project without the editor.

Limits: animations, sound data and object collision can be inspected but not edited; event graph state is not part of
game saves. See docs/PROGRESS.md for the full list.
