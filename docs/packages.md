# Install to Game, Export / Import Package

The loop: edit, **Install to Game**, make it active, play it from the game launcher. Sharing: **Export Package** writes one
`.ouproject` file; anyone with the game can import it, with or without the editor.

## Try it (2 minutes)

1. Open a project, make a change, then **File > Install to Game…** (saves first when there are unsaved changes; the
   Ctrl+S validation can refuse).
2. Answer **Make active and launch**. The game starts as its launcher starts it and plays the project.
3. Change something in the editor and choose **File > Update Installed Copy**; the game plays the new version next start.
4. **File > Export Package…** (or the Project Settings buttons) writes `<project>.ouproject`. Send it to someone.
5. They run the game launcher, tab **Projects > Import package…**, then **Launch with it**. No editor needed.
   From a shell: `ou-project import FILE.ouproject`, `ou-project activate ID`, `ou-game --config ~/.config/openunderworld/config.json`.

## What install does

Install **copies** the project's files into the game's per-user data folder, `$XDG_DATA_HOME/openunderworld/projects/<id>/`
(never the game folder), with an `install.json` recording where it came from. Why a copy and not a pointer:

- the game then never depends on a folder the editor can move, rename or half-write; a package imported by the launcher
  alone has no source folder at all, so one mechanism serves both;
- it holds exactly what the game reads (no `.cache`, `.autosave`, screenshots beyond one thumbnail);
- the cost is that edits do not reach it by themselves: **Update Installed Copy** replaces the copy (atomically: the new copy
  is built beside it and swapped in). The editor finds the copy again by its recorded source folder.

The *active* project is the launcher config's `launcher.active_project` (the installed id). The editor writes it to the
**game launcher's** config (`$XDG_CONFIG_HOME/openunderworld/config.json`), like the launcher's Projects page does, merging
into the file (other keys and hand edits stay). `ou-game --project DIR` on the command line wins over it, `--no-project` ignores
it, and an empty or missing entry is the unmodified game. **File > Launch Game (its project choice)** starts the game with that
config; Alt+G (Play in Game Window) is unchanged and plays the project folder with live reload.

## The package

A ZIP (stored / deflate, no ZIP64, written through a temporary file, read back and checked, an old file kept as `.bak`):

| Entry | Content |
|---|---|
| `ou-package.json` | schema `ou-project-package`, `format` (1), name, author, description, version, engine and editor version, `gameFingerprint` (SHA-256 of the game's `tru.exe`), every file's path, size and SHA-256 |
| `project.json`, `levels/`, `assets/`, `generated/`, `variants/` | the project as the editor saved it (graphs live in `levels/`) |
| `screenshots/<newest image>` | the thumbnail |

Which top-level project entries travel is one list, `kProjectEntries` in the engine's `src/project/Package.cpp`; a new project
section adds its folder there (and its loader to `kSections` in `PlayProject.cpp`). Never packaged: `.cache`, `.autosave`,
`*.tmp`, `*.bak`, other screenshots.

## Import: what it refuses

The editor's Import Package and the launcher's / `ou-project`'s import run the same code:

- destination: absolute, not existing, not the game folder or inside it (as New Project);
- entry names: absolute, `..`, backslash, drive, hidden (`.x`) or control-character names, duplicates, links and devices,
  encrypted or exotic compression, files the manifest does not list or lists but are missing;
- sizes: a file may inflate to no more than its declared size (and 512 MiB), 4 GiB in total, 20000 entries;
- every file's SHA-256 against the manifest; the folder is built beside the destination and renamed into place, so a refused
  or interrupted import leaves nothing;
- schema and `format`: a package of a newer format is refused with the version said; `project.json` must be an editor project
  (its own version check runs when the editor opens it);
- **warns** (does not refuse) when the package was made for another copy of the game data (`tru.exe` differs).

## Saves

A save records the project it was made with. The game **refuses to load** a save made with another project (or version of it)
or without one, naming both; the save list shows `[<project>]` or `[ANOTHER PROJECT]` beside each name. Pick the same project in
the launcher to play it. While `--project-watch` follows an editor session the load only warns, since the project changes under
its saves.

## Commands

`file.install-to-game`, `file.update-installed`, `file.export-package`, `file.import-package`, `play.installed-game`. Test steps:
`share-install` (`update`), `share-export` (`file`), `share-import` (`file`, `dest`, `open`), `share-active` (`id`),
`share-game`; probes `share.installed`, `share.installedDir`, `share.active`, `share.isInstalled`.

Test: `editor_install_share` installs, exports, imports into the game folder (refused), plays through `ou-game --config`, and
plays the package imported by `ou-project` into a fresh data home: all three runs equal `ou-game --project` tick for tick.
