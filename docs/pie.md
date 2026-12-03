# Play in Editor

The editor runs the level it shows. Edit mode is the **authored level**: the world does not tick, and every change is a
project edit. Play and Simulate run the **runtime**: the same World ticks as in the game, and nothing the run does
reaches the project unless you keep it.

| State | Viewport | Status bar |
|---|---|---|
| Edit | no border | `EDIT - authored level` (grey) |
| Play | green border | `PLAY - runtime` (green) |
| Simulate | blue border | `SIMULATE - runtime` (blue) |
| Paused | amber border | `... (paused)` (amber) |

## Starting a session

| Command | Where | What |
|---|---|---|
| Play (Alt+P) | toolbar, Play menu | Lara at the level start. Click the viewport to control her; Shift+F1 releases the mouse. |
| Play from Selection | toolbar arrow, Play menu | Lara at the selected player start or instance, dropped onto the floor below it, facing the editor camera's way. |
| Play from Here (Ctrl+Alt+P) | toolbar arrow, Play menu | Lara on the first collision surface straight below the editor camera. Refused when there is none. |
| Simulate (Alt+S) | toolbar, Play menu | Physics, scripts and AI tick without player input; the editor camera stays free. |

Open project edits are autosaved before a session starts.

## While it runs

* **Pause / Resume** (Pause key), **Step One Tick** (while paused: exactly one 1/60 s tick).
* **Time scale** (toolbar slider, 0.1 to 4, right-click resets to 1): scales the time fed to the simulation clock. A
  tick always stays 1/60 s, so a run at any scale is the same run, faster or slower.
* **Restart**: the level loaded fresh and Lara at the same start place again.
* **Save Screenshot** (F12): the next frame as `ou-editor-<frame>.ppm` in the project's `screenshots/` folder (no
  project open: the working directory).

## Stop

**Stop** (Esc) loads the level fresh, exactly as it was before Play: the Edit world is itself a fresh load (opening a
level makes a new World; Edit mode never ticks), and Stop makes the same fresh load again with the project's
overrides. The world's state hash after Stop equals the one before Play. The editor camera, the selection and the
project's overrides come back as they were.

**Stop and Keep Simulation Changes** (toolbar `Keep`, Play menu) does the same, then turns the runtime placement of the
selected placed objects the run moved into one project edit you can undo:

* script objects: their origin (moved more than 1 unit) and rotation;
* enemies: their position (their facing is not kept).

Only what the project's override model holds is kept: an intro's position and rotation. Joint states (a pressed plate,
an open door), carried items, health, collected pickups and script variables are runtime state and are not kept.
Locked instances are skipped. With no selected object moved the command is disabled.

## Limits

* A level opened from a save (`--load`) or a cinematic (`--cine`) comes back after Stop as the fresh load of its unit,
  not as the save.
* Play from Here takes the unit of the nearest placed instance when the ground below the camera is level terrain.
