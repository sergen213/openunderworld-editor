# OpenUnderworld Editor

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/X4J02COYWB)

An Unreal-inspired level and game editor for Tomb Raider: Underworld, built on the
[OpenUnderworld](https://github.com/sergen213/openunderworld) engine: the same World, renderer (OpenGL / Vulkan with ray tracing), Jolt physics,
water and ambient-occlusion systems the game uses, with Dear ImGui (docking) on top through the engine's own SDL3 window
and graphics API.

The engine is the `engine` submodule (pinned commit). The game and the editor are versioned and released separately.

## Build

```sh
git clone --recurse-submodules https://github.com/sergen213/openunderworld-editor.git openunderworld-editor
cmake -S openunderworld-editor -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build ou-editor
```

`-DOU_ENGINE_DIR=/path/to/openunderworld` builds against another engine checkout. Requirements are the engine's
(docs/BUILDING.md in the engine) plus GTest for the editor tests; Dear ImGui is fetched by CMake at a pinned hash.

## Run

`ou-editor-launcher` is the start screen (Qt 6; built when Qt 6 Widgets and Network are found): recent projects, New
Project (name, location, start level, blank or a copy of another project), the game directory with the engine's
validation, and the editor's renderer / window / layout / theme; Open starts `ou-editor` on the project
([docs/launcher.md](docs/launcher.md)). Inside the editor, a start screen (recent projects, New, Open) appears when no
project is given, and File > Project Settings / Save Project As… / Close Project / Show Project Folder manage the open
project ([docs/projects.md](docs/projects.md)). The editor runs directly too:

```sh
ou-editor --game-dir "/path/to/Tomb Raider Underworld" --level 'pc-w\l2_cliffclimb.drm' [--renderer opengl|vulkan]
```

`ou-editor` takes every `ou-game` flag (`ou-game --editor ...` starts it too). It opens in Edit mode: the world is
loaded and paused, the viewport camera flies with the right mouse button + WASD / QE (wheel: speed), pans with the
middle button and orbits with Alt + left button. Play (Alt+P) runs the game in the viewport (click it to control Lara,
Shift+F1 releases the mouse, Esc stops); Simulate (Alt+S) runs physics, scripts and AI without input. Stop puts the
world back as it was at Play. Layout and preferences live in `$XDG_CONFIG_HOME/openunderworld-editor/`.

`ou-editor --project DIR` opens a project at start (on its start level); `ou-game --project DIR` plays one in the
standalone game (its level overrides and event graphs; saves record it). Without `--game-dir` the editor uses the
launcher's configured game directory, else the game launcher's. `--layout ID` / `--theme ID` pick the start layout
preset and theme (`--list-layouts`, `--list-themes`). `ou-editor --version` prints the version, `ou-editor
--list-commands` the keyboard shortcut reference (docs/shortcuts.md).

## Download

[Releases](https://github.com/sergen213/openunderworld-editor/releases) carry an AppImage and a tarball of the same
bundle (`ou-editor-launcher`, `ou-editor`, the engine's `ou-game` / `ou-launcher` and tools), each with a `.sha256`.
They need x86_64 Linux with glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40 or newer), an OpenGL 4.6 / Vulkan
1.3 driver and your own copy of Tomb Raider: Underworld. `./OpenUnderworldEditor-*.AppImage` (or the desktop entry)
opens the launcher; `./OpenUnderworldEditor-*.AppImage editor [--game-dir DIR ...]` starts the editor directly;
`./OpenUnderworldEditor-*.AppImage game ...` (or `launcher`, `viewer`, ...) runs an engine program; from the tarball
run `./AppRun` the same way.

## Install and package

`cmake --install build --prefix PREFIX` installs `ou-editor`, `ou-editor-launcher`, the engine's `ou-game` and tools, and the manual
(`share/doc/OpenUnderworldEditor`). `tools/package.sh [OUT_DIR]` builds a Release tree and packs it as
`OpenUnderworldEditor-<version>-x86_64.tar.gz` with a `.sha256` (host libraries). Release bundles come from
`packaging/appimage/build-in-container.sh [OUT_DIR]`: the engine's Ubuntu 24.04 build image, an AppImage plus the same
tree as a tarball.

`ou-editor --self-test tests/editor/smoke.json ...` (alias `--editor-test`; `ou-game --editor --self-test ...` too) runs
a scripted editor session with checks (exit 0 pass, 1 fail, 2 malformed, 77 no display); ctest runs every
`tests/editor/*.json` as `editor_selftest_*` on OpenGL and Vulkan. `tests/editor/full_workflow.json` is the whole
editing workflow in one run.

## Documentation

* [docs/README.md](docs/README.md) — user manual (getting started, every area, [shortcuts](docs/shortcuts.md))
* [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — design
* [docs/AUDIT.md](docs/AUDIT.md) — Phase 0 audit of the engine
* [docs/PROGRESS.md](docs/PROGRESS.md) — engineering progress report

Original game data is read only and never written; the editor stores everything in a project directory.

## Credits

* [Dear ImGui](https://github.com/ocornut/imgui) v1.93.1-docking by Omar Cornut and contributors, MIT license: the
  editor's UI, with its SDL3, Vulkan and OpenGL 3 backends.
* [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) by Cedric Guillemet and contributors, MIT license: the
  viewport's translate / rotate / scale gizmo.
