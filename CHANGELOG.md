# Changelog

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
