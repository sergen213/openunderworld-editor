# Animation panel

Window > Animation. Inspect and edit the animations of Lara, the enemies and the script objects that have an anim set, play them
on an off-screen preview or on the selected object in the viewport, and follow Lara's live animation state in Play.

The panel also edits: tick **Edit mode** for a dope sheet, curves, pose handles in the preview, clip tools, events and
patterns, and import / export of animations (see "Editing" below). Edits are a project layer (`animations/<object>.json`),
never the game's files.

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

## Editing

Tick **Edit mode** (or the command "Animation Edit Mode"). Editing needs an open project and the Edit world (stop Play /
Simulate first); the toolbar says why it is off otherwise. Every operation is one undo step (Undo / Redo buttons, Edit >
Undo, the History panel), is saved with the project (**Apply (save project)** = File > Save) and shows at once.
A clip marked `*` in the list is edited, `+` is added by the project. **Revert clip** drops the edits of one clip, and
Clip tools > Revert every edit of this object drops them all.

- **What an edit is.** A clip you change is stored whole, replacing the game's clip of that id, or added under a new
  name and id (30000 and up). Keys are uniform: every key of a clip has the same time (`units per key`, 1/3000 s; 100 =
  30 Hz), so "moving a key in time" reorders key values, and "stretching" resamples. Lara's weapon and vehicle clips
  (other DRMs) are read only here; edit them from their own subject.
- **Dope sheet** (tab): a row per bone (arrow: show its 9 channels: rotation axis-angle X / Y / Z, scale, translation).
  A diamond is a key where the value changes. Click a key to select it and move the playhead, Shift-click extends the
  range, drag on empty cells box-selects, drag a selected range to move it in time, click the ruler to scrub, click a
  bone label to pick the bone.
- **Curves**: the picked bone's rotation as Euler degrees (the clip still stores axis-angle) or translation. Drag a point
  up / down to change that key's value; with a range selected the whole range moves together.
- **Pose**: the picked bone's Euler rotation and translation at the current key as fields, the pose handles' mode
  (Off / Rotate / Move, model or parent axes) and the onion skin.
- **Pose handles** (preview): click a bone joint to pick it; drag a ring to rotate it, or an arrow to move it, at the
  current key. A drag is one undo step. Children follow the bone like in the game. **Onion skin** draws the keys
  around the current one as faint bones (red before, blue after).
- **Clip tools**: insert / delete / duplicate / move / stretch / trim the selected keys; resample the clip to N keys;
  set the time per key; reverse; loop-blend (blends the last N keys into the first); mirror left / right (twice = the
  clip again); root motion scale and zero per axis; copy / paste keys (at the current key, overwriting or inserting);
  copy / paste / duplicate / rename / delete clips (renaming and deleting are for clips the project added); play the
  clip on Lara in Play / Simulate.
- **Events & patterns**: the clip's command events as a list (frame, command, parameter), and the anim patterns
  naming it: rate, once / loop, blend, start, next blend, mirror, blend type, and the clip list. Events keep their
  record layout (tru.exe 0x716F30); effect / sound records that hold pointers stay as the game has them.
- **Import / Export**: type a path to a `.gltf` / `.glb` with a skin and animations, or a `.bvh`, and press Read.
  - *Bone map*: the game's bones have no names, only an index, parent and bind pivot. The map pairs each bone with a
    file joint: first by name ("bone 12", what Export writes), then by position after fitting the file's rig to the
    model's bounding box and height, then by hierarchy. Every bone has a combo to change its joint (or "none": it
    follows its parent). The mapping report lists each bone, its joint and how it was paired; warnings say what was
    unmapped or skipped.
  - *Options*: units per file unit (glTF 280 per metre; BVH usually centimetres), Y-up file (glTF / BVH) or Z-up, a
    facing angle, root in place, units per key. The file's animation is resampled at the clip's key rate and each bone's
    rotation is retargeted by world-rotation change from the bind pose (a rest pose that differs from the game's is
    allowed), with quaternion continuity so a spin past 180 degrees does not flip; root travel is scaled by the height
    ratio between the rigs.
  - *Import* adds a new clip (name field) or **Replace the selected clip**: one undo step.
  - *Export* writes a glTF of the subject's model with its skin, and the selected clip as an animation
    (`<name>.gltf` + `.bin`), reusing the Import / Export panel's glTF writer. Exporting then importing the same clip
    reproduces its rotations (the editor test checks 2e-3 rad).

### Live

The edit publishes to the engine's animation override layer (`anim/AnimOverrides.hpp`) and the world re-reads its clips
at once (between ticks, with the same re-enter the level edits use):

- the preview, and **On instance** script objects in the viewport, play the edited clip immediately;
- Lara, the enemies and the script runtime see edited clips from then on: in Play / Simulate (a fresh world loads the
  edits; the world in use re-reads when you edit while it stands) and in `ou-game --project DIR`, which reads the same
  `animations/` directory;
- the event graph node **Play Lara Clip** (and the panel's "Play on Lara now") plays any clip of her library, an
  edited or added one included.

Limits: Lara and the enemies are not posed statically in the Edit viewport (the game poses them each tick), so use
Simulate to see them; clips of carried objects and the `--traversal chart` driver's request lengths are not refreshed
by the live reload (they pick edits up on the next world load); only command-event records without pointers are
editable.

### File format

`animations/<object>.json` (`<object>` = the DRM's stem, lower case: `lara`, `cat_panther`): the engine's
`ou-anim-overrides` document, version 1 (`docs/formats/ANIMATION.md` in the engine): clips (replaced by anim id or added
by name), command-event lists and pattern edits. Project format: the section has its own version, an upgrade chain
(empty so far), a refusal for a newer version, safer-save (write, read back, swap), Save As, autosave and recovery like
level documents, and it is listed in File > Project Settings under "Animation edits".

## Commands

Every operation is a command ("Animation: ..." in the palette, `anim.*` ids in docs/shortcuts.md): edit mode, insert /
delete / duplicate / move keys, trim, reverse, loop-blend, mirror, speed x2 / x0.5, root motion x2 / x0.5 / zero, copy /
paste keys, copy / paste / duplicate clip, revert clip / object, and Import / Export (which open the tab).

## Tests

- `tests/edit/test_anim_real.cpp`:
  - `AnimReal.LaraClipsMatchTheGameAndPose`: Lara's clips decode as the game's `AnimLibrary` decodes them; in-place
    poses keep the root at bind; the skinned preview matches `anim::skinVertices`; root motion, events and patterns
    are checked.
  - `AnimReal.ScriptObjectSetMatchesTheRuntime`: a script object's clips and skeleton match the script runtime's set.
- `tests/editor/animation.json` (`editor_selftest_animation_{opengl,vulkan}`): poses a script object in the viewport
  and restores it, previews Lara's clips (the preview's pixels change with the time, events and root motion are
  shown), then plays, drops Lara, and checks her live layers and the transition log.
- `tests/edit/test_anim_edit.cpp` (no game data): each clip operation on a synthetic clip, the Euler / axis-angle round
  trip and continuity, the undo / redo byte for byte, refusal of documents the engine cannot encode, project save / open /
  Save As / autosave / recovery of `animations/`, malformed files, BVH and glTF export-then-import on a synthetic
  skeleton.
- `tests/editor/animation_edit.json` (`editor_selftest_animation_edit_{opengl,vulkan}`): steps `anim-edit-*`, `anim-import`,
  `anim-export` (listed in `src/editor/EditorTestAnimEdit.cpp`) edit a script object's clip, undo / redo, import and
  export, save, close and reopen the project, and check the preview and the "On instance" pose change.
- `editor_game_project_play_anim` (`tests/project_play/make_anim_project.json`): the editor saves a project whose only
  edit is Lara's `ng_idle` at twice the speed; the ballcourt input script then runs through `ou-game` without the project,
  `ou-game --project` and the editor's Play. The project must change the simulation (state hash) and the standalone game
  must simulate it as the editor's Play does, tick for tick (the first 360 ticks equal). `editor_play_determinism` and
  `editor_game_project_play` (no animation edits) are unchanged: an unedited project keeps the tick hashes identical.
- Engine (`tests/test_anim_edit.cpp`, `AnimEditReal.*`, needs `OU_GAME_DIR`): Lara's library reads edited and added
  clips, a running world re-reads them mid-clip, a reloaded world picks up what was published, the event graph plays them
  on Lara, and enemy types read edited clips.
