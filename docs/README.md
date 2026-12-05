# OpenUnderworld Editor — user manual

The editor edits Tomb Raider: Underworld levels on the OpenUnderworld engine. The original game data is only read;
everything you change lives in a project directory and reaches the game as override documents.

## Getting started

1. **Build** (the engine's requirements, plus GTest for the tests):

   ```sh
   cmake -S openunderworld-editor -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
   ninja -C build ou-editor ou-editor-launcher ou-game
   ```

   `cmake --install build --prefix ~/.local` installs `ou-editor`, `ou-editor-launcher` (with Qt 6), `ou-game` and this
   manual; `tools/package.sh` builds a relocatable tarball (see the top-level README).
2. **Start the launcher** (`ou-editor-launcher`; the AppImage and the desktop entry open it): set the game directory on
   its Game page, then New Project… or Open a recent one ([launcher.md](launcher.md)). Or run the editor directly:

   ```sh
   ou-editor --game-dir "/path/to/Tomb Raider Underworld" --level 'pc-w\l2_cliffclimb.drm'
   ```

   Every `ou-game` flag works (`--renderer opengl|vulkan`, `--spawn X,Y,Z,YAW`, ...); without `--game-dir` it uses the
   launcher's game directory. The editor starts in Edit mode: the world is loaded and paused. Fly the camera with the
   right mouse button + WASD / QE.
3. **Open a level**: File > Open Level shows the Content Browser's Levels tab; double-click a unit
   ([content.md](content.md)).
4. **Create a project**: the launcher's New Project…, the editor's start screen, or File > New Project... in the
   editor, picks a directory outside the game directory. File > Open Project... (or `ou-editor --project DIR`) opens
   one; its overrides apply to the levels at once. File > Project Settings holds its name, description, start level
   and contents; File > Save Project As… duplicates it ([projects.md](projects.md)).
5. **Edit**: click an object in the viewport or the Outliner, move it with the gizmo (W / E / R), change it in the
   Details panel; place, duplicate and delete objects ([level-tools.md](level-tools.md)). Ctrl+Z / Ctrl+Y undo and
   redo every edit.
6. **Play**: Alt+P plays the level in the viewport (click it to control Lara, Esc stops); Alt+S simulates physics,
   scripts and AI without input. Stop puts the world back as it was ([pie.md](pie.md)).
7. **Save**: Ctrl+S validates and writes the project's level documents (atomically, a `.bak` kept).
8. **Play it in the game**: Alt+G (Play in Game Window) starts the standalone game in its own window on the level you
   are editing; saving in the editor updates it while it runs ([play-in-game.md](play-in-game.md)). From a shell:
   `ou-game --game-dir ... --project DIR [--project-watch]` runs the project's overrides and event graphs, as the
   editor's Play does. Saves made that way record the project; the game refuses to load one made with another project.
9. **Hand it over**: File > Install to Game puts it in the game launcher's Projects list; File > Export Package writes one
   `.ouproject` file others import with the launcher alone ([packages.md](packages.md)).

## Reference

- [Editor launcher](launcher.md) — projects, game directory, editor settings, starting the editor
- [Projects](projects.md) — the project folder, start screen, recent list, Project Settings, Save As, saving
- [Keyboard shortcuts and commands](shortcuts.md) — generated from the command registry
- [Play in Editor](pie.md) — Play, Simulate, pause / step, time scale
- [Play in Game Window](play-in-game.md) — the standalone game started from the editor, live reload on save, saves folder
- [Edit, save, see it in the game, share it](playing.md) — the whole loop in plain language, with troubleshooting
- [Install to Game, Export / Import Package](packages.md) — the game launcher's project list, the active project, one-file sharing
- [Level tools](level-tools.md) — placement, trigger volumes, layers, outliner filters, level management
- [Content Browser and asset catalog](content.md) — levels, objects, textures, import / export
- [Rendering](rendering.md) — view modes, renderer switching, ambient occlusion, ray tracing
- [Lighting and environment](lighting.md)
- [Materials](materials.md)
- [Water](water.md)
- [Effects](effects.md)
- [Physics and collision](physics.md)
- [Animation](animation.md)
- [Agent bridge](agent.md) — an AI agent drives the editor over MCP
- [Audio](audio.md)
- [Gameplay: interaction inspection and event graphs](event-graph.md)
- [Runtime panels](runtime-panels.md) — Log, Console, World Settings, History
- [Debugging and profiling](debugging.md)

## For developers

- [Architecture](ARCHITECTURE.md) — design, adding panels / test modules / project sections, automated testing
- [Progress report](PROGRESS.md)
- [Phase 0 audit](AUDIT.md)
