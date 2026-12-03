# Physics and collision

The **Physics** panel (Window > Physics, docked on the right) shows the World's Jolt scene and the game's collision,
read through the engine's debug view (engine `docs/EDITOR_HOOKS.md`, "Physics and collision debug"). Nothing here
changes the simulation: replays and saves stay bit-identical while it is open.

## The Jolt scene

- The header line: bodies, of them awake, the physics milliseconds per tick (World tick times), and the contacts
  of the last step while **Show > Physics > Contacts** is on.
- The scene holds bodies only while something can land (loose objects, vehicles, ragdolls, joint solids). In Edit
  mode a level usually has none: press **Simulate** to see them.
- **World**: the tick (60 Hz), gravity and units. Read only: they are the game's own values; changing them would
  change every replay and save, and the Jolt solver settings are private to the engine. The object layer table lists
  each layer's broad phase and the layers it collides with. **Shape colours** is the legend of the shape overlay.

## Bodies

The list filters by kind (terrain, collider, loose, joint, plate, joint3, hinge, ragdoll, vehicle, rope, character),
layer and awake / asleep. A row shows the owner intro (uid and object) when the body belongs to one; picking a row
selects that instance in the viewport and Outliner. Selecting an instance with a body shows its body.

The **Body** inspector shows every field the engine reports: key, owner, layer, motion, sensor, centre of mass,
rotation, linear and angular velocity, bounds, mass, friction, restitution. Below it, the owner object's collision
data from its DRM: class, primitives (shape, solid, segment, position, size, mass), markers, engagement sets and
the data's mass. Object collision is **read only**: the primitives come from the object DRM and the project override
layer has no record for them.

## Collision queries

Pick a **Tool** under Collision query. While a tool is on, the cursor previews it in the viewport and a click runs
it (instead of selecting) and pins the result:

| Tool | What it does |
| --- | --- |
| Ray cast | The view ray to the first face. Also casts the same segment through Jolt's narrow phase and shows how far its hit is from the collision mesh's (Jolt holds terrain only while it has bodies: Simulate first). |
| Sphere sweep | A sphere of the radius moved along the view ray: where it first touches. |
| Capsule sweep | An upright capsule (radius, height; its lower sphere centre on the ray) moved along the view ray. |
| Overlap (capsule) | An upright capsule standing where the view ray meets the collision: the faces closer than its radius (red crosses). |
| Ground probe | Straight down through the point under the cursor, from **Above** to **Below** it (Lara's step window by default). |

A result names the face: a terrain face's unit, terrain group (and its model-list index), or the object (intro uid)
whose moving solid it is, with the hit point, normal, face, material and mask. **Mask** chooses which faces count:
Lara's solid mask, the camera's, sight, or Lara's terrain only. **Select the object** selects the owner of a hit
object.

## Viewport overlays (Show menu)

- **Collision**: terrain triangles near the camera (green solid, grey not solid for the mask, red a disabled terrain
  group), **Moving solids** the doors / blocks / bodies in orange; **Markup** traversal markup; **Radius** limits both.
- **Physics**: Jolt shapes (coloured by kind), constraints, contacts, velocities, bounds (AABBs), centres of mass,
  grey when asleep, Lara's capsule and ground probe, camera records.

The overlays draw in Edit and Simulate (not in Play) and are remembered in the preferences.

## Terrain groups (editable)

**Terrain groups** lists each loaded unit's collision groups with their face counts. The checkbox turns a group's
collision on or off: one undoable edit saved in the project as the unit's `"terrainGroups": {"<model>": false}`
override, applied as the unit's collision loads (the unit reloads). **Reset** returns a group to the data's own
state. Groups without a model-list index cannot be overridden (no key); edits need an open project and Edit mode.
Scripts can still toggle groups while the game runs, as in the original.

## Simulate and Stop

Everything above works while simulating (paused or running): the body list and inspector follow the live scene and
contacts are recorded each step while their overlay is on. Stop restores the world as it was, with no bodies again.

## Tests

`tests/editor/physics.json` (`editor_selftest_physics_opengl` / `_vulkan`): the panel, query tools, overlays, the
terrain group override (saved, undo / redo, reset), Simulate (bodies, inspector, contacts, Jolt rays) and Stop.
`ou_edit_tests` `Edit.CommandsTerrainGroupOverride`; engine `Overrides.TerrainGroupsRoundTrip`,
`GameReal.LoadUnitDataAppliesTerrainGroupOverride`, `Physics.DebugViewLeavesTheSimulationAlone`.
