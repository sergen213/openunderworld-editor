# OpenUnderworld Editor

An Unreal-inspired level and game editor for Tomb Raider: Underworld, built on the
[OpenUnderworld](../openunderworld) engine: the same World, renderer (OpenGL / Vulkan with ray tracing), Jolt physics,
water and ambient-occlusion systems the game uses, with Dear ImGui (docking) on top through the engine's own SDL3 window
and graphics API.

The engine is the `engine` submodule (pinned commit). The game and the editor are versioned and released separately.

## Build

```sh
git clone --recurse-submodules <url> openunderworld-editor
cmake -S openunderworld-editor -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build ou-editor
```

`-DOU_ENGINE_DIR=/path/to/openunderworld` builds against another engine checkout. Requirements are the engine's
(docs/BUILDING.md in the engine) plus GTest for the editor tests; Dear ImGui is fetched by CMake at a pinned hash.

## Documentation

* [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — design
* [docs/AUDIT.md](docs/AUDIT.md) — Phase 0 audit of the engine
* [docs/PROGRESS.md](docs/PROGRESS.md) — engineering progress report

Original game data is read only and never written; the editor stores everything in a project directory.
