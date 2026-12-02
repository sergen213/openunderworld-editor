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
| 1 | Foundation: editor executable, ImGui docking workspace, renderer UI pass, modes | in progress |
| 2 | Essential editing: viewport, camera, selection, gizmos, outliner, details, undo/redo, save/load | planned |
| 3 | Content management | planned |
| 4 | Underworld level editor | planned |
| 5 | Rendering and physics tools | planned |
| 6 | Gameplay authoring | planned |
| 7 | Play in Editor | planned |
| 8 | Professionalisation | planned |

## Log
