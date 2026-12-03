# Content Browser and asset catalog

The Content Browser (bottom dock) lists every asset of the installed game and of the open project. Original game data
is read only: the editor never writes the bigfile archives.

## What is listed

| Folder | Assets | Where the names come from |
|---|---|---|
| Favourites / Recent | your starred assets; the last 20 opened, inspected or placed | editor preferences (`/content/favourites`, `/content/recent` in `editor.json`) |
| Levels/`<group>` | level unit DRMs (`pc-w\<unit>.drm`) | `\tr8\pc-w\unitlist.txt` (its folders, e.g. `levels\l2\...` → Levels/l2) |
| Objects | object DRMs, placeable by their `objectlist.txt` id | `\tr8\pc-w\objectlist.txt` |
| Other DRMs | DRMs named only by another DRM's dependency list (e.g. `g_pda`) | DRM header dependency lists, followed recursively |
| Textures, Materials, Meshes, Animations, Sounds | DRM sections of type 5, 10, 12, 2, 6, one entry per (type, section id) over the install, with the DRM it was first found in and how many DRMs carry it | the DRM headers' section tables |
| Bigfile/Data | fixed `tru.exe` paths (objectlist.txt, unitlist.txt, objlist.dat, locals.bin, padshocklib.tfb) | `docs/formats/CONTAINERS.md` |
| Bigfile/Unnamed/`<kind>` | records no name source reaches, by path hash, sorted by their first bytes (CDRM, FSB4, Mus!, !WAR, PNG, data) | — |
| Project/... | files in the project's `assets/` and `generated/` | the project directory |

A bigfile stores only path hashes, so a record has a name only when one of these sources names it. A record present in
`patch.000` is the patch's copy, as the game reads it.

DRM headers are read in the background (only the leading compressed block of each record): the status line shows the
count. Selecting an asset reads its header next.

## Using it

* **Search** matches names and paths; **Types** filters kinds; the sort is by name, kind, size (largest first) or uses
  (sections carried by the most DRMs first). **Grid** shows thumbnails, **List** a table.
* **Double-click** a level unit to open it in the viewport; other assets are inspected in the details column.
* **Details** show the path, kind, archive, stored size, path hash (section id for sections, FNV-1a content hash for
  project files), spec mask and sector, objectlist id, the name source; for DRMs the section counts by type, the
  dependencies (click one to go there; missing ones are marked) and the DRMs that depend on it.
* **Context menu / detail buttons**: Open (units), Place in level (objects: a new instance at the camera's orbit pivot
  in the current unit, through the project's edit commands — needs an open project in Edit mode), Copy path, Show
  references (objects: the loaded units' instances of it, click to select; project files: the project files whose text
  names it), favourites, Rename and Delete. Rename and Delete exist only for project files; a referenced file is not
  renamed, and deleting one asks first. Original assets show the reason these are disabled.

## Thumbnails

* Object DRMs and other named DRMs, and meshes: drawn off screen by the renderer (`Renderer::renderPreview`, the DRM
  decoded by `formats::loadDrmScene`; a mesh thumbnail keeps only that render resource's meshes). Generic shading: the
  original shaders need a level's lights and fog.
* Textures: the texture's own pixels (the mip closest to 128 px), aspect kept.
* Units, materials, animations, sounds and other records have none (the details column says why).
* Made in the background, a couple drawn per frame, 128 × 128, kept in one UI texture atlas. With a project open they
  are also stored in `<project>/.cache/thumbnails/<key>.rgba`; the key hashes the asset's place in the install
  (archive, record sector and size, section), the size and the generator version, so a changed install or generator
  gets new thumbnails.

## Editor test

`--editor-test` steps `content-wait`, `content-browse`, `content-select`, `content-thumbnail`, `content-place`,
`content-open`, `content-favourite`, `content-rename`, `content-delete`, `content-write`, `content-refresh` and the
`content.*` / `asset|<id>|<field>` probes (`src/editor/EditorTest.hpp`). Scenario: `tests/editor/content_browser.json`;
catalog unit tests: `tests/edit/test_assets.cpp`.

## Asset Inspector

Content Browser > right-click > **Inspect** (or double-click an object, DRM, mesh or texture) decodes the asset and opens
the **Asset Inspector**, a floating window (Window menu; closed by default after Reset Layout).

| Tab | What it shows |
| --- | --- |
| Preview | The asset rendered by the active renderer (`Renderer::renderPreview`). LMB orbit, RMB/MMB pan, wheel zoom, Frame. Unlit (albedo) toggle. Overlays drawn on top (not depth tested): wireframe, normals (blue), tangents (red), bones (green, selected bone orange), collision primitives (cyan solid, dark cyan non-solid; magenta markers and object bounds), mesh bounds (yellow). Large meshes are thinned (60k triangles, 6k normals). |
| Meshes | Per mesh: vertices, triangles, submeshes, bounds, LOD range, skin (skeleton, bones used), origin. Expand a mesh for its submeshes: material id, texture id (View opens it in the Texture tab), blend, two-sided, alpha test, draw group, shadow. |
| Vertices | Min/max of every vertex attribute (position, normal, tangent, binormal, uv, uv1, colours) and a scrolling table of every vertex with skin weights. |
| UVs | UV layout of one mesh / submesh (uv or light-map uv1), the 0..1 tile outlined; Fit range shows the whole tiling range; optional texture underneath (the submesh's texture, when the asset carries it). |
| Skeleton | Bone tree with pivots and bind positions (bind pose has no rotations: a bone sits at the sum of the pivots up its chain). Click a bone to highlight it in the Preview. |
| Collision | `physics::loadObjectPhysics` (model 0): segments, primitives (sphere / box / capsule, segment, size, solid flag, damage, mass), markers, HInfo markers, features, flags, bounds. Meshes and textures carry no collision: inspect the object DRM. |
| Validation | Degenerate triangles, NaN/inf values, unused vertices, out-of-range indices, zero-length normals, index counts that are not a multiple of 3, submeshes past the index buffer; per mesh and total, with examples, plus the decoder's warnings. |
| Texture | Texture viewer: mip level, channel isolation (RGBA / R / G / B / A / RGB), zoom, texel readout on hover (decoded values). Renderer's upload shows the texture the renderer uploaded for the current scene (`Renderer::uiTexture`, GL and Vulkan) when it is resident; otherwise the checkbox explains why it is off. Cube maps show face +X; mips over 2048 are not shown. |

Units are not inspected (open them in the viewport); animations, materials, sounds and scripts are listed only.

## Import and export

**Window > Import / Export** (or Content Browser > right-click > **Export...**) needs an open project: every import and
export lives in it, never in the game directory.

Data layers, each left alone by the others:

| Layer | Where | What |
| --- | --- | --- |
| Original data | the game's bigfiles | read-only; exports read it |
| Imported sources | `assets/imported/<name>/` | a copy of every file an import read (model, `.mtl`, `.bin`, images) |
| Generated | `generated/meshes/<name>.oumesh`, `generated/textures/<name>.png`, `generated/export/<name>/` | engine-ready project meshes, decoded textures, exports; rebuilt from the layers above |
| Overrides | `levels/<unit>.json` `"meshes"` | where project meshes are placed (undo / redo like every edit) |
| Cache | `.cache/` | thumbnails, re-import scratch |

The registry `assets/registry.json` keeps, per product: its kind, the source path, the source's SHA-256 at the last
import, the import settings, the copies it depends on, the files it made and a history (import, reimport, retexture,
export, with UTC times).

- **Import** a model (`.gltf`, `.glb`, `.obj`) or texture (`.png`, `.jpg`). Models: every triangle primitive of the glTF
  scene with its node transforms, or every OBJ face (polygons fan-triangulated), one submesh per primitive / material,
  base-colour texture (or colour) per submesh, alpha mode and two-sidedness. Units: *Game units per file unit* (280 =
  metres, the default) and *Y up* (glTF, most OBJ files). Skinned glTF meshes come in as their bind pose (static). Audio
  is not imported: the engine plays only the game's sound banks.
- **Registry**: *Check sources* compares each source's SHA-256 with the registry; *Reimport* imports a source again
  with its settings (from the copy under `assets/` when the source is gone) and reloads units that place it; *Place*
  puts a model at the camera's pivot in the current unit (*Solid when placed*: Lara, the camera and rays meet it);
  *Retexture* gives a model's submesh an imported texture.
- **Placed in this unit**: position, rotation (degrees), scale and *Solid* of each placement, *Remove*.
- **Export** the Asset Inspector's asset: *Export model (glTF)* writes `.gltf` + `.bin` + PNG textures (positions,
  normals, UVs, vertex colours, submeshes as primitives with materials, skeleton joints at the bind pose with inverse
  bind matrices and skin weights; Y-up metres through the root node, so an export imports back to its own vertices);
  *Export texture (PNG)* writes the Texture tab's texture and mip.

In game: the placements are `formats::ProjectMeshPlacement`s of the unit override set: `loadLevelScene` draws them
(origin tag ` @project <uid>`), `game::loadUnitData` adds solid ones to the unit's collision (engine
docs/EDITOR_HOOKS.md "Project meshes").
