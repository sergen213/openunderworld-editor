# Editor launcher

`ou-editor-launcher` is the editor's start screen, like Unreal's Project Browser: it lists your projects, makes new
ones, keeps the game directory and the editor's start settings, and starts `ou-editor`. The AppImage and the desktop
entry open it; `OpenUnderworldEditor-*.AppImage editor ...` still starts the editor directly. It is a Qt 6 program, built
when Qt 6 Widgets and Network are installed (as the engine's `ou-launcher`).

> This launcher is the editor's. The game's own launcher has a **Projects** tab for installed projects and packages
> ([playing.md](playing.md)); an editor project reaches it with File > Install to Game or a `.ouproject` package.

## Projects

The list holds the projects you opened recently (the same list as the editor's File > Recent Projects): name, path,
when it was last opened, its start level, and a thumbnail when the project has screenshots (the newest image in its
`screenshots/` folder; File > Save Screenshot, F12, makes one). Type in the filter box to narrow it by name or path.

| Button | Does |
|---|---|
| New Project… | the wizard below |
| Open (or double-click) | starts `ou-editor --project DIR` with the editor settings |
| Browse… | open a `project.json` or a project folder that is not in the list; it is added and opened |
| Show in File Manager | opens the project's folder |
| Locate… | for a project shown greyed (its folder is gone): point the list at where it is now |
| Remove from List | forgets it; its files stay |
| Editor Without Project | starts the editor on chapter 0's unit with no project |

### New Project

* **Name** — also the project's folder name.
* **Location** — the folder it goes in (remembered). Refused: a relative path, anywhere inside the game directory, a
  folder that already holds a project, a file. The reason shows under the fields and on the disabled Create button.
* **Start level** — the unit the editor opens the project on: the chapters (named from the game's own text), then every
  unit of the game's unit list. Stored as `settings.startLevel` in `project.json`.
* **Template** — Blank, or a copy of an existing project (a recent one, or Other project…): its levels, assets,
  generated files, variants and settings; not its autosaves, cache or screenshots.

Create & Open makes the project with the editor's own project code ([projects.md](projects.md)) and opens it.

## Game

The Tomb Raider: Underworld install the editor reads. Browse or type it; Validate runs the engine's importer checks
(read only: the `tru.exe` build and the bigfile archives) and shows what it found. When the game's own launcher
(`ou-launcher`) has a game directory, it is shown with **Use It**; the game's `config.json` is only read, never written.

## Editor

| Setting | Applied |
|---|---|
| Renderer | Auto, Vulkan or OpenGL. Vulkan is greyed, with the reason, when this machine has no Vulkan 1.3 loader / GPU (the engine's own requirement). |
| Window | width × height, fullscreen, vsync |
| Default layout | a layout preset the editor opens with (`ou-editor --layout`), or keep its last layout |
| Theme | the editor's colour theme (`ou-editor --theme`), or keep its current one |

Changes save at once and apply the next time the editor starts.

## Version

The editor and engine versions, links to the GitHub repository and releases, and **Check for Updates**: asks the
GitHub releases API for the latest release of `sergen213/openunderworld-editor` and compares it with this version
(nothing is downloaded or installed).

## Starting the editor

Open starts `ou-editor` from the launcher's own folder as a child process, with
`--config $XDG_CONFIG_HOME/openunderworld-editor/config.json [--project DIR] [--layout ID] [--theme ID]`. Its output
goes to `$XDG_STATE_HOME/openunderworld-editor/logs/editor-<time>.log`; when it exits with an error the launcher shows
the end of that log. The launcher stays open (several editors may run); closing it while an editor runs only hides it
until the editor exits.

`ou-editor` started without `--game-dir` uses the same configuration: `--config`'s game directory, else the launcher's
config (all of it: renderer, window), else the game launcher's game directory. With none of them it exits and says to
set one here.

## Files

| File | Holds | Written by |
|---|---|---|
| `$XDG_CONFIG_HOME/openunderworld-editor/config.json` | game directory, renderer, window, graphics, controls (the engine's config format; seeded from the game's on first start) | the launcher; the editor's in-game menus during Play |
| `$XDG_CONFIG_HOME/openunderworld-editor/launcher.json` | default layout, theme, last project location | the launcher |
| `$XDG_CONFIG_HOME/openunderworld-editor/editor.json` | recent projects and when each was opened (and the editor's own preferences) | the editor; the launcher for the project list |

The launcher and every running editor share the project list. Each one records what it did to it (opened a project,
removed one) and, when it writes `editor.json`, applies just those changes to the list in the file at that moment, so
a project you remove in the launcher while an editor runs stays removed, and a project an editor opens after the
launcher added one keeps both.

`ou-editor-launcher --self-test` runs the launcher's checks offscreen (ctest `editor_launcher_self_test`, in scratch
XDG directories); `--tab N` opens a page, `--grab FILE.png` saves a picture of the window.
