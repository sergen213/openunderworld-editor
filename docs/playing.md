# Edit, save, see it in the game, share it

The whole loop in plain language. Details live in [play-in-game.md](play-in-game.md) (the game window) and
[packages.md](packages.md) (install and packages).

## 1. Edit and save
Open or create a project, change things (move an object, add an event graph, import a model), then **Ctrl+S**. Save checks
the project first; if it finds a problem it tells you and writes nothing. Your edits never touch the game folder: they live
in your project folder.

## 2. See it in the real game
**Alt+G** (Play menu > Play in Game Window) starts the standalone game in its own window on the level you are editing.
If you have unsaved changes it asks: *Save and play*, *Play last saved* or *Cancel*.

Leave the game open. Change something in the editor and press **Ctrl+S**: within about a second the game shows
"Project reloaded" and your change is there. Lara, her health and the camera stay where they are; the level's objects start
again from the new data. If the saved project is broken the game says so on screen and keeps the old data.

**Stop Game** (Play menu or the Game Window panel) ends it. Its saves go to the project's `.cache` by default, so test
saves never mix with your real ones (change this in the Game Window panel).

## 3. Put it in your game launcher
**File > Install to Game…** saves, then copies the project into the game's own project list (in your user data folder, never
the game folder). Answer *Make active and launch*. From now on the normal game launcher plays it:

1. Open the game launcher, tab **Projects**.
2. Pick the project, **Launch with it** (or **Make active**, then **Play**).
3. **No project (plain game)** goes back to the unmodified game.

After more edits use **File > Update Installed Copy**. The game shows `PROJECT: <name>` on its menus while a project is
active.

Saves remember which project made them. The game **refuses** to load a save made with another project, or with a different
version of it, and tells you which project to pick. The save list shows the project name beside each save.

## 4. Share it
**File > Export Package…** writes one file, `<name>.ouproject`. Send it to anyone who owns the game. They need only the game
launcher: **Projects > Import package…**, then **Launch with it**. The editor is not required. In the editor, **File >
Import Package…** unpacks it into a new project folder you can open and edit.

Import refuses unsafe packages (paths that escape the folder, links, files that do not match their checksums, a project
format that is too new, a destination inside the game folder). If the package was made for a different copy of the game data
it warns but still imports.

## Troubleshooting
- **"ou-game is not next to ou-editor or on PATH"**: start the editor from the AppImage or put `ou-game` on your PATH.
- **The game does not show my change**: you must save (Ctrl+S); unsaved edits are not played. Check the Game Window panel's log.
- **"Project reload refused"** on screen: the saved project did not load; the message says why. Fix it and save again.
- **"Not loaded: that save was made with another project"**: pick the project that made the save (launcher > Projects), or the
  plain game for a save made without one.
- **The launcher plays the plain game**: no project is active (Projects > Make active). If the active project was removed the
  game says so and plays plain.
- **Import says "does not match the manifest's hash"**: the file was damaged or edited; ask for it again.
- **Warning "made for a different copy of the game data"**: levels may not match your game files; the import still worked.
- **Install to Game is greyed out**: open a project and stop Play / Simulate first.
- From a shell: `ou-game --project DIR [--project-watch]` plays a folder; `ou-project list|import|export|activate` manages
  installed projects and packages without any window.
