# Effects panel

Window ▸ Effects (bottom dock).

- **From selection** (or type an object name) loads the object's decoded effects from `pc-w\<object>.drm` through the
  engine's effect library:
  - particle definitions;
  - glows, ribbons, bolts, lights and fades;
  - event records (birth records are event 0).
- **Particles** lists each definition: rate, life, emitter duration, velocity, random velocity, acceleration, spawn
  radii, texture / materials, and its colour and size keys (colour bytes with 0x80 = 1.0).
- **Preview birth effects** (Edit mode) starts the birth records at the selected instance's world matrix, or at the
  camera pivot. Each definition's **Preview** starts that definition alone. The editor advances the effect system at
  60 Hz while a preview runs, so the level's other live effects move with it.
- **Stop preview** stops the emitters. Live particles finish (the editor keeps ticking for up to 30 s).
- **Tweaks** (rate, life, velocities, radii, key colours and sizes) edit an editor-local copy that only the preview
  starts. The game data and what the world runs stay as decoded; there is no override path for effect data.
  Tweaks are not saved. **Reset tweaks** returns to the decoded values.
- Glows, ribbons, bolts and lights are read-only.
- The header shows the whole effect system's live counts (particles, emitters, glows, ribbons, bolts), in Edit and
  during Play / Simulate.

## Tests

- `tests/editor/effects.json` (GL and Vulkan), on `fx_waterfall_cliffclimb_ist` (uid 3933, 19 definitions, 12 birth
  records): the preview starts and lives, tweaks restart it, and after Stop the preview owner is gone; live counts in
  Play.
- gtest `FxReal.CliffclimbWaterfallEffectsDecode`: decode; a preview on a System; a 4x-rate copy spawns more
  particles; Stop drains.
