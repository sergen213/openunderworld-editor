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

## Tests

`tests/editor/level_placement.json` (OpenGL and Vulkan): the palette scan and its classification, a click placement,
drag-free placements of a prop and an enemy (rendered, live in Play), a new trigger volume, a handle drag, a resize
that makes Lara's start position fall inside it and the Enter event in Play, the saved document. `ou_edit_tests`
`EditReal.PlacementPaletteAndTriggerVolume` checks the scan and the commands on real data; the engine's
`ScriptRealData.TriggerShapeOverride` and `Overrides.*` check the override itself.
