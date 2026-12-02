# Editor engineering progress report

Persistent log of the editor work (brief rule 26). Newest first within each section. Architecture:
[ARCHITECTURE.md](ARCHITECTURE.md); audit: [AUDIT.md](AUDIT.md).

## Baseline (Phase 0)

* Engine tree: `main` `12632a1` (0.62.2), tag `baseline/pre-editor`; engine-side editor work on branch `int/editor`
  (worktree `openunderworld-work/wt-editor`). No uncommitted work existed on engine `main` when the work started. The editor
  has its own repository (this one) since 2026-12-01; the engine is its `engine` submodule.
* Build: Release, Ninja, GCC 14 — builds clean (417/417 targets).
* Tests: see "Baseline ctest" below.

## Milestones

| # | Milestone | State |
|---|---|---|
| 0 | Audit, baseline, architecture | done |
| 1 | Foundation: editor executable, ImGui docking workspace, renderer UI pass, modes | in progress |
| 2 | Essential editing: viewport, camera, selection, gizmos, outliner, details, undo/redo, save/load | planned |
| 3 | Content management | planned |
| 4 | Underworld level editor | planned |
| 5 | Rendering and physics tools | planned |
| 6 | Gameplay authoring | planned |
| 7 | Play in Editor | planned |
| 8 | Professionalisation | planned |

## Log
