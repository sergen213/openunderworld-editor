# Water

The **Water** panel (Window menu) lists the water volumes of the loaded units: the `watervolume` intros the engine
turns into water boxes (`game::findWater`). Each row shows the surface height, size, and whether it has sea waves or a
current. Click selects the volume's intro (double-click focuses the viewport); move or turn it with the gizmo.

## Editing

Needs an open project and Edit mode. Every edit is one undoable step saved in the unit's override document
(`levels/<unit>.json`, `"water"`, engine format version 2). The volume is read when the unit loads, so an edit
re-enters the unit (Lara and the camera keep their place).

- **Surface z**: the world height of the rest surface (the data's depth over the bottom; 0 = the box top).
- **Half extents**: the box's half size in its own frame.
- **Sea waves**, **wave scale**, four **waves** (kx, ky, height share, speed in rad/s).
- **Current** strength, radius and horizontal-only. The source / sink markers come from the data and are not editable.
- **Reset to the data's own** removes the override.

The drawn water surface is the unit's water mesh; the volume sets swimming, buoyancy, the under-water view and the
sea waves the Original water shaders draw.

## Viewport and look

- **Shapes** (Off / Selected / All): the box (blue), the surface plane (cyan), the current from source to sink
  (orange).
- **Look (Enhanced water)**: water quality, detail, colour palette and open sea: the same graphics settings as the
  Rendering panel, applied live and kept in the preferences.
- **Debug view**: Enhanced water's views (normals, water depth, reflection hits, sun glint, fresnel, wave field) in
  the editor viewport only. Greyed with Original water.

## Tests

`tests/editor/water.json` (`editor_selftest_water_opengl` / `_vulkan`): shapes, surface raised over the camera (the
view goes under water), waves off, bounds, undo / redo, saved document, reset, all six debug views.
