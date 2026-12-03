# Lighting and environment

Two panels (Window menu): **Lighting** and **Environment**. Edits need an open project and Edit mode; they are
saved in the unit's override document (`levels/<unit>.json`, engine format version 2) and undo / redo like any edit.

## Lighting panel

- Lists every light of the loaded units (`unit/light:N`) with type, colour, intensity and radius. Click selects
  (Ctrl toggles, Shift selects a range), double-click focuses the viewport on it. Picking a light in the viewport or
  outliner selects its row.
- The selected light: colour and intensity (stored as colour x intensity), radius, lit flag, spot outer / inner cone,
  near width and direction, fade distance / range, flicker period (greyed when the light has no flicker table).
  Position: move it with the viewport gizmo. Shadow slot, falloff curve and cookie come from the light's DTP and are
  not editable.
- **On** / **Solo** columns: an editor-only preview. Unchecking On switches that light off; Solo switches every other
  loaded light off. The preview is published over the project's overrides and never saved; **Clear preview** ends it.
- **Shapes** (Off / Selected / All): range spheres for point lights, outer and inner cones plus a direction arrow for
  spots, drawn in the light's colour (grey when it is off).

## Environment panel

Per loaded unit (the current one by default): fog colour / near / far, under-water fog, ambient, sun azimuth /
elevation and colour (greyed when the unit has no sun record), PSSM split fractions, shadow depth / slope bias and far
plane. While a control is dragged the viewport previews the value on the current unit's look; releasing it writes one
undoable edit and re-decodes the unit. **Reset to the unit's own** removes the override.

The sky dome, sun cookie and screen filter are shown read-only (they come from the unit's data). Time of day and
brightness (exposure) are in the Rendering panel.

## Tests

`tests/editor/lighting.json` (`editor_selftest_lighting_opengl` / `_vulkan`): light list, shapes, preview off / solo
(image diffs in the lighting view, project not dirtied), light override edits with undo / redo, environment edits
reaching the frame's unit look, the drag preview, the saved document and reset / undo.
