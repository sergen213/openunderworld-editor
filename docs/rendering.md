# Rendering in the editor

## Rendering panel (Window > Rendering)

Every graphics setting the game has, applied live through the game's own apply path (`HostContext::setGraphics`, the
AUDIO/VISUAL > GRAPHICS menu's): what the viewport shows is what the game draws with those settings.

| Section | Settings |
|---|---|
| Renderer | Vulkan / OpenGL (a change swaps the backend before the next frame; the editor UI moves with it), preset (Enhanced / Original), shaders (TRU's translated / generic) |
| Image | MSAA, FXAA, shadows (generic sun shadow map; tru.exe's PSSM with the Original preset), HDR, tone map (Original / AgX), brightness, effects |
| Ray tracing | mode (auto / off / sun shadows / full), shadow rays per pixel, local-light shadows, reflections, sun GI |
| Ambient occlusion | auto / off / CORTAO / ray traced, CORTAO samples |
| Water | Original / Enhanced, detail, colour palette, open sea (FFT / procedural) |
| Atmosphere and weather | atmosphere level, sun shafts, weather (unit's / rain / snow / off), snow build-up |
| Upscaling | AMD FSR, quality, sharpness, frame generation, Anti-Lag |
| Time of day | default / day / night / cycle, day length, the cycle's clock |

"Default (…)" rows follow the preset; the value in brackets is what it resolves to now. A row the current renderer
cannot honour is greyed, and its tooltip says why: ray tracing and RT AO need the Vulkan renderer on a device with ray
queries, FSR, frame generation and Anti-Lag need Vulkan (and the driver's support), MSAA / FXAA are off under FSR, the
water detail / colour / open-sea rows are Enhanced water's, sun shafts need atmosphere Medium or High, the clock moves
only the cycle (it runs on game time, so it stands still in Edit mode; indoor units keep their own lighting).

The top of the panel shows the renderer, the ray-tracing summary, the AO actually drawn and the upscaler state.
**Revert to launch settings** returns to the graphics the run started with.

### Where the settings live

The editor's graphics are stored in its preferences (`$XDG_CONFIG_HOME/openunderworld-editor/editor.json`,
`/rendering/graphics` as command-line flag values, `/rendering/brightness`) and applied at the next start on top of the
launch's settings. They are never written to the game's config: while the editor is attached the engine writes no
graphics back to `--config`'s file, not even from the in-game menu during Play. The renderer is not stored: the launch's
`--renderer` (or config) picks it.

## Viewport view modes

The **View Mode** button (top right of the viewport, left of Show) and the palette's "View Mode" commands switch the
scene image (`FrameOptions::debugView`, both renderers):

| Mode | Shortcut | Shows |
|---|---|---|
| Lit | Alt+4 | the normal frame |
| Albedo (unlit) | Alt+3 | texture x vertex colour |
| Wireframe | Alt+2 | triangle edges by material colour |
| World Normals | | normal x 0.5 + 0.5 |
| Depth | | view distance, white at the menu's Depth range |
| Ambient Occlusion | | the frame's AO term (white without AO) |
| Lighting Only | | the generic shading's light on white (TRU's translated materials cannot show theirs apart) |
| Shadow Cascades | | the sun shadow map's 3 cascades |
| Material IDs | | a colour per material id |
| Overdraw | | fragments per pixel |

A mode the renderer does not draw is greyed with the reason. The mode and depth range are preferences (`/viewport`).

## Show menu: Collision and Markup

* **Collision**: the collision triangles within the radius of the camera — green solid, grey not solid for the default
  query mask, orange object shapes (moving / scripted colliders).
* **Markup**: the traversal markup (ledges, ladders, poles, beams, water, climb holds …): its points joined in order, a
  cross at the first point, one colour per markup type.
* **Radius**: how far from the camera they are drawn (500 – 50 000 units).

## Tests

`tests/editor/render_views.json` (every view mode drawn and different from Lit, the shortcuts, the depth range, the
overlays) and `tests/editor/render_settings.json` (water, brightness, time of day and its clock, AO, RT, image
settings, a renderer swap and back, revert) run on OpenGL and Vulkan; `tests/test_editor_render.cpp` checks the flag
mapping. Their screenshots land in `build/src/editor/editor_selftest/<scenario>_<renderer>/`.
