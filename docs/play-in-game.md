# Play in Game Window

The editor starts the real game, `ou-game`, in a window of its own on the project you are editing, and keeps it up to
date while you save. What plays there is what Play in the editor shows (the same level overrides and event graphs,
tick for tick); the game is the standalone one, with its own menus, audio, saves and controls.

## Starting it

| Command | Shortcut | What |
|---|---|---|
| Play in Game Window | Alt+G | the level you are editing; Lara at its start (or where Open Level put her) |
| Play in Game Window from Selection | | Lara at the selected player start or instance, dropped onto the floor, facing the camera's way |
| Play in Game Window from Here | | Lara on the ground below the editor camera |
| Stop Game | | closes the game window (SIGTERM; killed after 3 s if it ignores that) |
| Focus Game | | raises the game window |

They are in the Play menu; the toolbar has **Play in Game** and **Stop Game**, and the Game Window panel (Window menu)
has all of them. The game plays the project **as saved**. With unsaved changes the editor asks first: **Save and
play** (saves, then starts), **Play last saved** (starts with the files as they are; your edits stay unsaved) or
**Cancel**. A project that was never saved, a game already running, and Play / Simulate in progress refuse with the
reason.

One game at a time. The game is `ou-game` next to `ou-editor` (a build tree, an install, an AppImage's `usr/bin`),
else the one on `PATH`. It gets the editor's game directory, the launcher's configuration file (controls, language,
window) when it exists, the editor's renderer, field of view and every graphics setting that differs from a default
one, and `--no-movies`. Anything else you want (`--width 1920 --height 1080`, `--no-audio`, `--weapon uzi`, ...) goes
into the panel's **Launch options**, which are appended last and win; they are kept in the editor's preferences.

## Saves

The game's own saves never mix with yours unless you choose so (Game Window panel > Saves, effective at the next
start): **Project** (default) keeps them in the project's `.cache/game-saves/`, **Fresh each time** empties that folder
at every start, **My own saves** uses your normal save folder. The game folder is never written. Saves made in the game
record the project; loading one made without it prints a warning.

## While it runs: saves reach the game

The editor starts the game with `--project-watch`. When you press Ctrl+S, the game notices the new files within about
half a second, reads the whole project again, and, if it is complete and valid, swaps it in without restarting: Lara
stays where she is with her health and the camera, the level is entered again in place so objects, enemies, lights and
event graphs follow the new data ("Project reloaded" shows for two seconds). A project that does not load (a file
half-written, a document the game's data refuses) is refused: the game keeps playing the old data and shows "Project
reload refused: <file>: <why>" for six seconds; saving again fixes it. Edits you have not saved are not in the game.
Details: the engine's `docs/EDITOR_HOOKS.md` ("Following the project's saves").

## The game's state in the editor

The toolbar shows `game running (pid N)`, `game stopped` or `game exited with code N`, and the Game Window panel shows
the level, the saves folder, the log's path and its last lines. When the game exits with an error the editor says so
with the last log line and opens the panel. The log is
`$XDG_STATE_HOME/openunderworld-editor/logs/game-<time>-<editor pid>.log` (the first lines are the command line and the
saves folder). Closing the editor stops a running game.

## Limits

* **Focus Game** asks the game to raise itself (a signal). X11 does; a Wayland compositor that refuses to let a program
  raise its own window only flashes the game's taskbar entry.
* The game starts from the level start or the chosen place; it does not continue a Play-in-Editor session.
* A reload enters the current unit again: script objects and enemies restart from their intros and event graphs start
  from the beginning, as in the editor after an edit; neighbouring units load fresh when Lara reaches them.
* Edits in other folders than the project's (the game folder) are never involved: the game folder is read only.

## Tests

`editor_selftest_play_in_game_opengl` / `_vulkan` (the prompt, the child game, a save reaching it, Stop, Focus, the
`--spawn` of Play from Selection) and `editor_game_project_launch`: the game started by the editor plays the ballcourt
lever script tick for tick as `ou-game --project` does; a project swapped under a running `ou-game --project-watch`
before its first tick plays the first 360 ticks as a fresh load of that project does; half a saved project is refused
and the run goes on; a good one is reloaded mid-run.
