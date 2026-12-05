# Projects

A project is a folder you choose, never inside the game directory. Everything you change lives there; the game data
is only read.

```
project.json        {"schema": "ou-editor-project", "version": 2, "name", "description", "author", "notes", "gameDir",
                     "settings": {...}}
levels/<unit>.json  one override document per edited unit (the engine's format plus the editor's metadata)
levels/<unit>.graph.json  the unit's event graph
assets/  generated/  variants/  screenshots/
.autosave/  .cache/ the editor's recovery copies and throwaway files
```

`settings` holds project-wide choices; `startLevel` is the unit `ou-editor --project DIR` opens on when no
`--level` / `--chapter` is given (without it: chapter 0's unit). The file format is versioned; older versions are
migrated when opened (`src/edit/Project.cpp`) and written in the current version by the next save. Version 2 added
`description`, `author` and `notes`; a version-1 project opens with them empty. An editor older than the file's
version refuses to overwrite it.

## Making and opening one

* In the launcher ([launcher.md](launcher.md)): New Project… (name, location, start level, blank or a copy of another
  project), Open, Browse…, Locate…, Remove from List.
* In the editor: the start screen (below), File > New Project…, File > Open Project…, File > Recent Projects.
* From a shell: `ou-editor --project DIR`; `ou-game --project DIR` plays it in the standalone game (`--project-watch`: and
  follows its saves); Alt+G does that from the editor ([play-in-game.md](play-in-game.md)). Install to Game and Export Package hand the project to the game launcher and other
  people ([playing.md](playing.md), [packages.md](packages.md)). Project Settings has a Version field the launcher shows.

### Start screen

`ou-editor` started without a project shows a start screen: your recent projects (name, folder, when last opened,
description; double-click opens one), New Project…, Open Project… and Continue Without Project (the game data's own
levels, nothing editable). Untick Show at startup to skip it; File > Start Screen brings it back.

### Recent projects

File > Recent Projects and the start screen list the projects you opened, most recent first (20 kept). An entry
whose folder no longer holds a `project.json` is removed when the menu or the start screen opens, with a note naming
it. The list is shared with the launcher; see [launcher.md](launcher.md#files) for how both keep each other's changes.

Both the launcher and the editor refuse a relative path, a folder inside the game directory, a folder that already
holds a project and a file. A copied project gets the template's levels, assets, generated files, variants and
settings, not its autosaves, cache or screenshots.

## Saving

Ctrl+S validates every level document against the game's original unit and writes all of them atomically (temporary
file, flush, read back, previous file kept as `.bak`). Autosave writes `.autosave/` copies every few minutes; after a
crash the editor offers them when the project opens again.

File > Save Project As… writes the project, unsaved edits included, to a new folder (the same refusals as a new
project) and continues there; the old folder stays as it was last saved. Use it to duplicate a project.

File > Close Project asks Save / Don't Save / Cancel when there are unsaved changes. File > Show Project Folder
opens the folder in the file manager.

## Project Settings

File > Project Settings opens a window with:

* **Name, Description, Author, Notes, Start level.** They apply at once and are written by the next Save (they are
  not steps in the undo history). A start level that is not a unit of the game data is flagged.
* **Project.** The folder, the format version (an older one says it is upgraded by the next Save), when
  `project.json` was last saved, and the game directory the project was made for. When the editor runs another game
  directory, Bind to the editor's game directory records that one instead (written by the next Save).
* **Contents.** Every level document with its override count, whether it differs from the saved file, and its
  validation problems (hover the count for the list). Open loads the level; Revert asks first, then removes every
  override of that level in one step that Undo brings back (its event graph stays). Then the event graphs, the
  imported meshes (those no level places are marked) with Delete Unused Meshes… (asks first; deletes the generated
  mesh and its imported source copies; cannot be undone), and the layers.
