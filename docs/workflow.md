# Workflow: layouts, Search Everywhere, themes, recent lists, progress

## Layouts

**Window > Layouts** arranges the workspace for a task. A preset docks every panel in its default place and opens the
panels the task needs (the others stay closed; open them from **Window**):

| Preset | Open panels |
|---|---|
| Level Design | Viewport, Outliner, Details, Content Browser, Placement, Organize, History, World Settings |
| Lighting & Rendering | Viewport, Outliner, Details, Lighting, Environment, Rendering, Materials, Water, Log |
| Gameplay | Viewport, Outliner, Details, Triggers & Events, Event Graph, Interaction, Enemies, Player, Log |
| Debugging / Profiling | Viewport, Outliner, Details, Log, Console, Profiler, Runtime Stats, Validation, Physics |
| Animation & Audio | Viewport, Outliner, Details, Animation, Audio, Effects, Content Browser |
| AI Assist | Viewport, AI Agent (wide column, top right), Details, Log, History |

Every preset docks the AI Agent panel in the right column too, closed until *Window > AI Agent* (or Agent > Open AI Agent Panel).

**Save Layout As...** keeps the current arrangement (docking, window places and sizes, which panels are open) under a
name; it is listed in the same menu and restored by clicking it. **Delete Saved Layout** removes one. **Reset Layout**
returns to the default workspace. Saved layouts live in the editor preferences (`editor.json`, key `layouts`), so they
apply to every project. The presets are also commands (`window.layout-level-design`, ... in the palette and Search
Everywhere).

## Search Everywhere

**Ctrl+T**, or **Shift** pressed twice, or **Tools > Search Everywhere**. Type words (all must match, any order, case
ignored); **Up / Down** pick, **Enter** acts, **Esc** closes.

| Result | Enter |
|---|---|
| Command | runs it, as its menu item (a disabled one tells why) |
| Panel | opens and focuses it |
| Level | opens the level (Edit mode only) |
| Instance (the loaded units' placed things; by name, type or key such as `intro:3831`) | selects it and focuses the camera on it |
| Asset (the Content Browser's catalog and the project's files) | selects it in the Content Browser |
| Preference | shows its value in the Console (`set` there changes it) |

With no text the popup lists the recent levels and assets.

## Themes

**Window > Theme**: Dark (default), Light, High Contrast (black panels, white text and borders, yellow accent) and Slate
(Unreal-like blue grey). Applied at once and kept in the preferences (`theme`). Status texts (errors, warnings, Play /
Simulate state) use shades chosen per theme.

## Recent levels and assets

**File > Recent Levels** reopens one of the last 20 levels opened (any way: Content Browser, Levels panel, Search
Everywhere). **File > Recent Assets** selects one of the last 20 assets placed, opened or found with Search Everywhere in
the Content Browser; the Content Browser's **Recent** folder shows the same list.

## Progress

Long operations show in the status bar with a bar each: the asset catalog's header scan (headers read / queued), the
placement palette's unit scan (units / all), thumbnails being made, a level preview capture. A level load shows its bar
on the loading screen.
