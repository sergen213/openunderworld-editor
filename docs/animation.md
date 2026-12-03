# Animation panel

Window > Animation. Inspect the animations of Lara, the enemies and the script objects that have an anim set, play them
on an off-screen preview or on the selected object in the viewport, and follow Lara's live animation state in Play.

The panel is inspection only. The engine decodes clips straight from the DRMs and has no override path for animation
data (project overrides cover intros, IMF and lights), so clips cannot be edited or saved. The (?) next to the subject
says so.

## Subject

- **Subject**: Lara (clips from `pc-w\lara.drm`, model from her current outfit), every enemy of the running world, and
  every script object with an anim set (an anim-graph set, or a switch / door clip set). Before the world first ticks
  the script objects come from a preview of the loaded units (the same list the Interaction panel shows). Enemies
  exist only once the world ticked.
- **From selection**: the primary selection's enemy or script object (disabled with a reason otherwise).
- **Pop out**: undocks the panel into a large floating window; drag its title back onto a dock to dock it again.

## Clips

The object's animation list in list order (Lara also lists her weapon and vehicle clips, `<object>:<clip>`, from the
game's animation library). Columns: length in seconds, command events, anim patterns naming the clip. A clip that does
not decode is greyed out; its tooltip gives the reason. Filter by name with the field above the list.

## Preview and timeline

- The preview is the model skinned on the CPU with the clip's pose (`anim::sample`, `worldMatrices`, `skinVertices`)
  and drawn off screen by the renderer's preview path. Drag to orbit, mouse wheel to zoom. While playing, the preview
  updates at most 30 times a second.
- **Bones** draws the skeleton over the preview; hovering a segment in the Bones tab marks it in red.
- Timeline: scrub with the slider. The buttons are first, previous key, play / pause, next key and last. The speed
  field also takes negative values. Loop wraps at the end; without it, playback stops there.
- **In place** keeps the root segment at its bind position. Clear it to see the root motion in the preview.
- **On instance** (script objects, Edit mode only) poses the object's own meshes in the viewport with the clip. Turning
  it off, changing the subject, entering Play or Simulate, or a scene rebuild puts the meshes back as the game posed
  them. Lara and enemies are posed by the game every frame, so it is disabled for them (the tooltip says why).

## Tabs

- **Clip**: animation id, key count and timing, the clip's command events and the anim patterns that name it. "go"
  jumps to an event. Pattern fields: rate, once / loop, blend frames, start frame, the next request's blend, mirror,
  blend type. Event frames are as decoded; some lie past the clip's own end, for example drop_to_ledgeb has one at
  frame 40 of 31.
- **Root motion**: the root segment's travel over the clip (x, y, z curves, relative to its start), with a top-down
  path marking the current time.
- **Bones**: segment hierarchy (indented by depth), parent, bind pivot, and the model-space position in the current
  pose.
- **Lara live**: while the world ticks (Play / Simulate), her player state, clip, clip time, rate, blend-space and
  sub-layer clips. Below that are the crossfade layers of her animation controller (clip, time, rate, weight, fade,
  loop / additive / mirror; blend partners indented), and the flinch overlay when it plays. **Preview her clip** loads
  her current clip into the preview at the same time.
  The transition log records, once per tick, every change of her state or clip and every clip restart. Each entry has
  the tick, from -> to state, from -> to clip, the new clip's time and the number of crossfade layers. Use it to find
  wrong transitions: filter by state or clip name, or clear it. It keeps the last 2000 entries and survives Stop, so
  the last run can still be read in Edit mode.

## Tests

- `tests/edit/test_anim_real.cpp`:
  - `AnimReal.LaraClipsMatchTheGameAndPose`: Lara's clips decode as the game's `AnimLibrary` decodes them; in-place
    poses keep the root at bind; the skinned preview matches `anim::skinVertices`; root motion, events and patterns
    are checked.
  - `AnimReal.ScriptObjectSetMatchesTheRuntime`: a script object's clips and skeleton match the script runtime's set.
- `tests/editor/animation.json` (`editor_selftest_animation_{opengl,vulkan}`): poses a script object in the viewport
  and restores it, previews Lara's clips (the preview's pixels change with the time, events and root motion are
  shown), then plays, drops Lara, and checks her live layers and the transition log.
