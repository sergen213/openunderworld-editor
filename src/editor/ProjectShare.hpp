// Install to Game, Update Installed Copy, Export / Import Package (docs/packages.md): the editor's side of the game's
// project list and the .ouproject files (engine src/project/Package.hpp does the work; the game launcher and `ou-project`
// use the same library, so neither side needs the other installed).
#pragma once

#include <filesystem>
#include <string>

#include "editor/EditorContext.hpp"

namespace ou::editor {

class CommandRegistry;

// Why the share commands cannot run now ("" = they can): a project is open and the editor is in Edit mode.
std::string shareBlocked(EditorContext& c);

// Install to Game: saves (asking when there are unsaved changes; the Ctrl+S validation refuses a broken project), copies the
// project into the game's installed list (or updates its copy there), then asks to make it the active project and
// launch the game. "" = done or asked, else why not.
std::string installToGame(EditorContext& c);
// Update Installed Copy: the same for a project that is installed already; no questions after it.
std::string updateInstalled(EditorContext& c);
// Export Package: `file` ("" = ask for it) written as a .ouproject after saving (asking when unsaved).
std::string exportPackage(EditorContext& c, const std::filesystem::path& file);
// Import Package: asks for the package and the new project folder, then offers to open it. With `file` and `dest` no
// questions: unpacks now, "" or the refusal's reason; `open` then opens it.
std::string importPackage(EditorContext& c, const std::filesystem::path& file = {}, const std::filesystem::path& dest = {}, bool open = false);
// The installed project the config's launcher.active_project names, now `id` ("" = none): written to the game launcher's config.
std::string setActiveProject(EditorContext& c, const std::string& id);
// The game started as its launcher would (its config: the active project, the user's settings), not on this project.
std::string playInstalledGame(EditorContext& c);

void registerProjectShareCommands(CommandRegistry& r);

} // namespace ou::editor
