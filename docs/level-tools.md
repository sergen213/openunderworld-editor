# Level tools

Placement, trigger volumes and the other level-editing tools. They edit the open project's override documents
(`levels/<unit>.json`); the game data is never written. Every edit is one undoable step.

## Placement palette

**Window > Placement** lists every object type the game's units place. The list is read once per session from all units
of `unitlist.txt` (a background scan; the progress bar shows it), so each type is classified the way the engine treats
its instances:

| Category | Where the engine decides it |
|---|---|
| Enemy | `ai::isEnemyObject` (the object has an enemy type) |
| Pickup, Checkpoint, Breakable, Grapple, Vehicle | `game::loadUnitData` (pickups and weapon pickups, checkpoints, class-30 breakables, grapple targets, motorcycles) |
| Trigger, Door, Switch, Scripted | the script runtime's object kind (`script::Runtime`) |
| Water, Cinematic, PlayerStart, Marker, Prop | `watervolume`, `cinematic_object`, `player`, marker id 0xFFFA, anything else |

For each type the panel shows its object id, runtime kind, how many units place it and how many instances the current
unit has, its most common intro flags, how many of its instances carry intro data or an intro script, and the most
instances one of its intro scripts names (script links).

**How a type is placed in the current unit** (the Place column and the note below the list):

* **copy** — the type's instances carry intro data or an intro script. Those live in the unit's own DRM, so a new
  instance copies one of this unit's instances (the override's `copyOf`): its data, script and spline come along. A
  copy drives the same instances its source's script names.
* **new** — the engine builds the runtime object from the type alone (enemies, checkpoints, motorcycles, breakables,
  grapple targets, pickups without a reward index, props and markers, doors and switches without scripts). A new door or
  switch has its clips but no script, so it drives nothing.
* **-** — not placeable here, with the reason as a tooltip: types whose data or script exist only in other units, the
  player start (move the unit's own player intro instead).

Trigger volumes and planes are always placed as **new** editor triggers (a copy would carry the original's script and
its doors / cameras; use Duplicate for that) with a 200-unit box (planes: 200 x 200) as their shape.

Placing:

* drag a row onto the viewport: it is placed on the surface under the cursor;
* **Click to place**, then click the viewport (Shift+click keeps placing; Esc or a right click stops);
* **Place at camera pivot**.

The point snaps to the grid in X / Y when grid snapping is on. A placed instance is not dormant or hidden (those flag
bits are cleared), so it is introduced with its unit and is live in Play.

Listed for inspection only: unit lights (edited in place in the Lighting panel; no record adds one), traversal markup
(ledges, ladders, poles, ropes: collision markup of the terrain), portals and streaming data.

Counts come from the data as the scan read it: instances the project added are not counted, and a project's published
edits of original instances (type changes, deletions) show in them.

## Trigger volumes

A trigger's shape is in its intro data (box half extents or sphere radius for volumes, a rectangle for planes;
`docs/formats/SCRIPTS.md` in the engine). The editor stores a changed shape as a trigger override
(`"triggers": {"<uid>": {"original"?, "values"}}` in the unit's document; engine `formats::UnitOverrides::triggers`):

* an original volume takes the new shape only while its data still reads the recorded original (as light and water
  overrides do);
* an editor volume (no intro data) has its shape only in the override.

Edit it in **Details > Trigger shape** (box / sphere, half extents or radius; planes: half size and one-sided) or drag
the yellow handles the viewport draws on the selected trigger: one per face (planes: per edge, spheres: one for the
radius). Resizing is symmetric about the trigger's origin; the outline follows the drag and the edit is made at release.
**Reset to the data's shape** removes the override of an original volume.

The unit re-enters after each shape edit. In Play the runtime tests the shape as the game does (Lara's position + 200
up); entering fires the trigger's Enter / FirstIn / In events (the Triggers & Events panel lists them). An editor
volume has no script, so it fires only those events.

Deleting a trigger removes its shape record too; duplicating one copies it.

## Arranging (Organize panel)

The Organize panel's Arrange section, also in the command palette (`arrange.*`). Each operation is one undo step for
the whole selection, which must lie in one unit (its frame). Pivots are the instances' origins.

- **Align** X / Y / Z to the lowest, middle or highest pivot.
- **Distribute** along an axis: 3 or more pivots, evenly spaced between the outermost two, their order kept.
- **Mirror** through the selection's centre on an axis: positions reflected, each rotation R becomes S R S (the object
  faces the mirrored way), scales kept.
- **Randomise**: a random rotation offset within +/- the given degrees per axis, and a uniform scale factor in a range.
- **Replace with** the Placement panel's selected type: the selected objects keep their transform and take the new
  object id. Retail objects keep their intro data and script (a warning names them): those were written for the old
  type.

## Copy and paste

Ctrl+C copies the selected placed objects as JSON to the system clipboard; Ctrl+V pastes them into the current unit,
centred at the camera pivot, as new editor objects (one undo step). The text works in another unit, another project and
another editor session:

```
{"schema": "ou-editor-clipboard", "version": 1, "centre": [x, y, z], "items": [
  {"unit", "uid", "objectId", "position", "rotation", "scale", "flags": [4], "copyOf": uid | null,
   "needsSource": bool, "trigger": TriggerShape | null}]}
```

An object's intro data and script live in its unit's DRM. An item that has them (`needsSource`) pastes only into its own
unit, as a copy of the retail object `copyOf`; elsewhere it is skipped with a warning. Other items (blank editor objects,
plain props) paste anywhere as new objects of their type, with their trigger shape. IMF placements and lights cannot be
copied: units have fixed lists of them.

## World organisation

Editor-only metadata, kept in the project and never published to the game:

- **Layers** (Organize > Layers): `project.json` `settings.layers` = `{name: {"hidden", "locked"}}`; an instance's layer is
  its metadata `layer`. A hidden layer's objects are not drawn or picked in the editor viewport (the game shows them); a
  locked layer refuses moves, property edits and deletion of its objects. Assign puts the selection on a layer.
- **Tags** (Organize > Tags): metadata `tags`; tag / untag the selection, click a tag to select its objects.
- **Selection sets**: `settings.selectionSets` = `{name: ["<unit>|intro:<uid>", ...]}`; restoring selects the members that
  are loaded (missing ones are reported).
- **Outliner filters** (Outliner > Filters): search text, kinds, layer, unit, tag, modified only (objects the project
  changes: moved, set, added, deleted, reshaped) and script type (none, any, or the intro script's native base type such
  as `triggervolumebase`). Save a filter under a name (`settings.outlinerFilters`) and load it later.
- **Level sections** (Organize > Level sections): the loaded units and their portals (`formats::Portal::toUnit`), marked
  loaded or not. Focus points the camera at a portal; Open loads its unit as the current one. Units cannot be loaded or
  unloaded one by one: the World streams them around the player.

## Levels (Levels window: Window > Levels)

Every unit the install has (the palette's scan, cached with it), with its chapter (`*`: a chapter starts there), DRM
size, retail intro / IMF / light / portal counts, distinct object types, whether the project edits it, and its portal
neighbours (the units it depends on for streaming). Double click or Open loads a unit as the current one.

- **Notes**: per-level text kept in `project.json` `settings.levels.<unit>.notes`.
- **Preview**: Capture preview (the open unit only) points the editor camera at the unit's instances from above,
  draws it unlit (the Albedo view: no fog), waits for the scene to settle, takes a viewport screenshot and keeps a 320x180 crop in
  `<project>/.cache/level-previews/<unit>.ppm`; the camera and selection come back afterwards.
- **Level files**: the game's DRMs are never written, so a "level" saved by the editor is always the base unit plus an
  override document:

  ```
  {"schema": "ou-level", "version": 1, "unit": base unit, "name": label,
   "document": the project document (levels/<unit>.json form),
   "resolved": [{uid, objectId, position, rotation, scale, flags, scriptId, data, editor}, ...]}
  ```

  `resolved` lists the unit's intros with the overrides applied, for other tools; import ignores it.
  - **Save as variant** (duplicate a level) writes one to `<project>/variants/<name>.ou-level.json`; **Load** replaces the
    unit's edits with the variant's as one undo step.
  - **Export** writes one anywhere; **Import** loads one into the open project (any project), also one undo step.
    Editor objects whose uids another unit of the project uses are renumbered; project meshes whose asset the project
    lacks are dropped (both warned). The document is validated against the unit first.

## Measuring and bounds

- **Measure** (Levels panel, or `tools.measure`): click points on surfaces in the viewport. Each segment shows its
  length, rise, horizontal run and slope; a third point adds the angle at the middle point; a fourth click starts again.
  Esc or right click stops.
- **Bounds** (Levels panel, or `view.bounds`): the selected objects' world bounding boxes (collision, else render meshes)
  with their size.

## Tests

`tests/editor/level_placement.json` (OpenGL and Vulkan): the palette scan and its classification, a click placement,
drag-free placements of a prop and an enemy (rendered, live in Play), a new trigger volume, a handle drag, a resize
that makes Lara's start position fall inside it and the Enter event in Play, the saved document. `ou_edit_tests`
`EditReal.PlacementPaletteAndTriggerVolume` checks the scan and the commands on real data; the engine's
`ScriptRealData.TriggerShapeOverride` and `Overrides.*` check the override itself.

`tests/editor/level_organize.json` (OpenGL and Vulkan): align / distribute / mirror / randomise with undo and redo, copy
and paste (same unit, another project, a neighbour unit, refused text), replace with `bat_enemy` (live in Play), a
layer hidden (meshes not drawn) and locked (a move refused), tags, a selection set, saved outliner filters, the
sections. `ou_edit_tests` `Organize.*` covers batches, the arrange math, the clipboard format, layers, sets and filters
without game data.

`tests/editor/level_manage.json` (OpenGL and Vulkan): the level list's numbers, notes, a preview capture (cached file,
its pixels, the panel texture), a variant saved / loaded, export, import into another project, measurements (exact
points and real viewport clicks), bounds. `ou_edit_tests` `LevelFiles.*` covers the file format, uid renumbering, refused
files and the measurement math; `EditReal.PlacementPaletteAndTriggerVolume` checks the level list's metadata on real
data.
