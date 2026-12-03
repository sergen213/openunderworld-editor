# Runtime panels

Five panels show the running game. They read the World after each tick (Play, Simulate, Step One Tick) and also work in
Edit, where they show the loaded level before any tick. Open them from **Window**. Each panel's first line says what
you are looking at: `Edit: ...` or `Play tick N (paused)`.

Clicking a uid row (an enemy, a trigger volume, an event's object, a grapple target) selects that instance: the
Outliner and Details follow. An object made at runtime that no loaded unit places cannot be selected; the editor says so.

## Player

Lara's state name, clip, clip time and rate, the clip being mixed from, blend layers (clip + weight), the chart state
when `--traversal chart` drives her, position, velocity, speed, yaw / pitch, health, the unit she is in, water (markup
index, head under water, air), the ledge or climb hold she is on, fall start height and last landing, the grapple target
and sprint use.

## Camera

The game camera (in Edit and Simulate the viewport shows the editor camera; this panel still shows the game camera):
the orbit camera's mode (1 on foot, 4 free climb, 11 hang, 19 under water, 20 surface), the mode record, whether a unit
camera spline plays, the camera unit, distance, pivot, position, target, yaw / pitch, FOV, the level camera volume it
follows, and the active camera trigger volumes (clickable).

## Triggers & Events

- **Inside**: trigger volumes Lara is inside, and the other instances a volume holds.
- **Events**: the script events of the last 2000 events, newest first, with their tick (enter, firstin, in, out, cross,
  use, activate, start, main, checkpoint, ...). Filter by kind or uid; **Clear** empties the log. Every tick is
  recorded, also when several run in one frame (fast forward).
- **Failures**: script calls that failed, per object, with a count.
- **Call Trace**: tick **Trace script calls** to record every script function call (from, to, vtable slot; last 2000).
  It costs a little per call, so it is off by default. It stays on across Stop / Restart until you untick it.

The log starts over when the World is replaced (Stop, Restart, opening a level).

## Enemies

Every enemy with uid and type, AI mode and time in it, health, position, distance to Lara, time since it last perceived
her, and its clip. Dead enemies are greyed. Enemies spawn with the first tick, so the list is empty in Edit.

## Runtime Stats

Jolt body count and awake bodies, the cost of the last tick split into script, physics and Lara (average and worst over
the last 600 ticks, and a graph), and effect counts (particles, emitters, ribbons, glows, bolts, faces, filters).

## Tests

`tests/editor/runtime_panels.json` (GL and Vulkan): l2_cliffclimb, Play 120 frames; checks the event kinds
(`enter`, `firstin`, `in`), the volumes Lara starts in, three live sharks, camera mode 1 with trigger 3852, Lara `idle`
in `ng_idle`, the call trace on and off, row selection (enemy 4021, volume 3852) and that Stop clears the log.
