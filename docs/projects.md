# Projects

A project is a folder you choose, never inside the game directory. Everything you change lives there; the game data
is only read.

```
project.json        {"schema": "ou-editor-project", "version": 1, "name", "gameDir", "settings": {...}}
levels/<unit>.json  one override document per edited unit (the engine's format plus the editor's metadata)
levels/<unit>.graph.json  the unit's event graph
assets/  generated/  variants/  screenshots/
.autosave/  .cache/ the editor's recovery copies and throwaway files
```

`settings` holds project-wide choices; `startLevel` is the unit `ou-editor --project DIR` opens on when no
`--level` / `--chapter` is given (without it: chapter 0's unit). The file format is versioned; older versions are
migrated when opened (`src/edit/Project.cpp`).

## Making and opening one

* In the launcher ([launcher.md](launcher.md)): New Project… (name, location, start level, blank or a copy of another
  project), Open, Browse…, Locate…, Remove from List.
* In the editor: File > New Project…, File > Open Project…, File > Recent Projects.
* From a shell: `ou-editor --project DIR`; `ou-game --project DIR` plays it in the standalone game.

Both the launcher and the editor refuse a relative path, a folder inside the game directory, a folder that already
holds a project and a file. A copied project gets the template's levels, assets, generated files, variants and
settings, not its autosaves, cache or screenshots.

## Saving

Ctrl+S validates every level document against the game's original unit and writes all of them atomically (temporary
file, flush, read back, previous file kept as `.bak`). Autosave writes `.autosave/` copies every few minutes; after a
crash the editor offers them when the project opens again.
