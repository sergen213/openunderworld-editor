# Debugging and profiling

Four tools: the **Console**, the **Profiler**, the **Log** (with error / warning counters in the status bar) and
**Validation**. Open the panels from **Window**; Validation also runs from **Tools > Validate Level**.

## Console

Type a line and press Enter. **Tab** completes the word under the cursor (several matches: the common part, and the list
printed); **Up / Down** walk the history (last 100 lines).

| Line | Does |
|---|---|
| `<command id>` or `run <id>` | runs a registered editor command, exactly as its menu item / shortcut (`play.simulate`, `file.save`, ...); a disabled one prints why |
| `commands [filter]` | lists command ids and labels |
| `get <pointer>` / `set <pointer> <json>` | reads / writes a preference by JSON pointer (`get /timeScale`, `set /cameraSpeed 4000`); `get /` shows all |
| `tp <x> <y> <z> [yaw]` | Play only: Lara to that world point in her current unit, dropped onto the floor below, yaw in degrees |
| `cam <x> <y> <z> [yaw pitch]` | the editor camera to that point, angles in degrees |
| `stats` | frame, tick, mode, unit, frame / draw / tick times, instances, physics bodies, enemies, Lara's position, memory |
| `clear`, `help` | empty the output, list the above |

## Profiler

- **CPU**: per drawn frame, the frame time, the CPU time of the renderer's `drawFrame` (submission), and the
  simulation of the ticks that ran in that frame split into script, physics and Lara. Last / average / worst over the
  last 600 frames, and graphs.
- **GPU**: the time of each render pass on the GPU. Only with Vulkan, and only when the editor was started with
  `OU_VK_PRESENT_STATS=1` in the environment (the timestamps cost GPU time, so they are off otherwise).
- **Rendering**: ray-tracing state, BLAS / TLAS counts and builds, resident meshes / textures / materials, loaded units
  and instances.
- **Memory**: the process's resident memory.

## Log

Severity toggles show their counts; the **source** box keeps one prefix (`ou-game`, `ou-editor`, `[imgui-error]`, ...).
The status bar shows how many error and warning lines arrived since start or since the Log's **Clear**; click a counter
to open the Log showing only that severity.

## Validation

**Validate** checks the open project and the loaded units and lists problems; click one to select its instance.

| Check | Level | What |
|---|---|---|
| `project` | error | a project record that would stop a save (malformed, unknown uid / index, mismatched original, bad editor uid) |
| `deleted-referenced` | warning / error | a deleted intro still named: an editor copy made from it, editor metadata for it (warnings), a script object's tested-instances list (error) |
| `duplicate-uid` | error | one intro uid placed by several loaded units, or one editor uid added by several units |
| `non-finite` | error | an instance whose transform has NaN / infinity |
| `outside-unit` | warning | an intro more than 2000 units outside its unit's collision bounds |

Retail data has a few `outside-unit` intros of its own (l2_cliffclimb: 2).

## Tests

- `tests/editor/debugging.json` (GL, Vulkan): console commands, built-ins, completion and history; `tp` in Play
  checked against Lara's position; profiler samples; log counters and the status bar's open; validation after a
  duplicate + delete + a far move, and row selection.
- `tests/editor/profiler_gpu.json`: GPU pass times present exactly with Vulkan + `OU_VK_PRESENT_STATS` (its Vulkan
  ctest sets it).
- `tests/edit/test_validation.cpp`: every check on synthetic input (NaN transform, bounds, duplicate uids, deleted
  intros named three ways).
