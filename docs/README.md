# OpenUnderworld Editor — user manual

The editor edits Tomb Raider: Underworld levels on the OpenUnderworld engine. The original game data is only read;
everything you change lives in a project directory and reaches the game as override documents.

## Getting started

1. **Build** (the engine's requirements, plus GTest for the tests):

   ```sh
   cmake -S openunderworld-editor -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   ninja -C build ou-editor ou-game
   ```

   `cmake --install build --prefix ~/.local` installs `ou-editor`, `ou-game` and this manual;
   `tools/package.sh` builds a relocatable tarball (see the top-level README).
2. **Run** against your installed game:

   ```sh
   ou-editor --game-dir "/path/to/Tomb Raider Underworld" --level 'pc-w\l2_cliffclimb.drm'
   ```

   Every `ou-game` flag works (`--renderer opengl|vulkan`, `--spawn X,Y,Z,YAW`, ...). The editor starts in Edit mode:
   the world is loaded and paused. Fly the camera with the right mouse button + WASD / QE.
3. **Open a level**: File > Open Level shows the Content Browser's Levels tab; double-click a unit
   ([content.md](content.md)).
4. **Create a project**: File > New Project... picks a directory outside the game directory. File > Open Project...
   (or `ou-editor --project DIR`) opens one; its overrides apply to the levels at once.
5. **Edit**: click an object in the viewport or the Outliner, move it with the gizmo (W / E / R), change it in the
   Details panel; place, duplicate and delete objects ([level-tools.md](level-tools.md)). Ctrl+Z / Ctrl+Y undo and
   redo every edit.
6. **Play**: Alt+P plays the level in the viewport (click it to control Lara, Esc stops); Alt+S simulates physics,
   scripts and AI without input. Stop puts the world back as it was ([pie.md](pie.md)).
7. **Save**: Ctrl+S validates and writes the project's level documents (atomically, a `.bak` kept).
8. **Play it in the game**: `ou-game --game-dir ... --project DIR` runs the project's overrides and event graphs in the
   standalone game, as the editor's Play does. Saves made that way record the project; loading one without it (or with
   another project) prints a warning.

## Reference

- [Keyboard shortcuts and commands](shortcuts.md) — generated from the command registry
- [Play in Editor](pie.md) — Play, Simulate, pause / step, time scale
- [Level tools](level-tools.md) — placement, trigger volumes, layers, outliner filters, level management
- [Content Browser and asset catalog](content.md) — levels, objects, textures, import / export
- [Rendering](rendering.md) — view modes, renderer switching, ambient occlusion, ray tracing
- [Lighting and environment](lighting.md)
- [Materials](materials.md)
- [Water](water.md)
- [Effects](effects.md)
- [Physics and collision](physics.md)
- [Animation](animation.md)
- [Audio](audio.md)
- [Gameplay: interaction inspection and event graphs](event-graph.md)
- [Runtime panels](runtime-panels.md) — Log, Console, World Settings, History
- [Debugging and profiling](debugging.md)

## For developers

- [Architecture](ARCHITECTURE.md) — design, adding panels / test modules / project sections, automated testing
- [Progress report](PROGRESS.md)
- [Phase 0 audit](AUDIT.md)
