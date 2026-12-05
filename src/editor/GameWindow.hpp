// The standalone game started from the editor (docs/play-in-game.md): `ou-game --project DIR --project-watch` as a child
// process with its own window, on the level being edited. The editor's saves reach it while it runs (the game reads the
// project again when its files change, engine docs/EDITOR_HOOKS.md "Playing a project"). At most one at a time.
#pragma once

#include <sys/types.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "editor/EditorContext.hpp"

namespace ou::editor {

class CommandRegistry;

struct GameWindow {
    enum class State : uint8_t { None, Running, Exited };
    State state = State::None;
    pid_t pid = 0;
    int exitCode = 0;          // Exited: the exit code, 128 + the signal when it was killed
    bool stoppedByUser = false; // Exited after Stop Game (a SIGTERM is no failure)
    std::filesystem::path log;  // the child's stdout and stderr
    std::vector<std::string> command; // the last command line (program first)
    std::string unit, saves;    // the level it was started on; where its saves go (a folder, "" = the user's own)
    double stopAsked = 0;       // Notifications::now() of Stop Game (SIGKILL follows after 3 s)
    GameWindow() = default;
    GameWindow(const GameWindow&) = delete;
    GameWindow& operator=(const GameWindow&) = delete;
    ~GameWindow(); // a running game is stopped with the editor

    // Last `n` lines of the log ("" lines dropped).
    std::vector<std::string> logTail(size_t n) const;
    // "not started" | "running (pid N)" | "exited with code N" | "stopped".
    std::string status() const;
};

// The editor's one GameWindow (made on first use).
GameWindow& gameWindow(EditorContext& c);

// Where the game's saves go (project: the project's .cache, fresh: that, emptied each start, real: the user's own).
enum class SaveFolder : uint8_t { Project, Fresh, Real };
SaveFolder saveFolder(const EditorContext& c);
void setSaveFolder(EditorContext& c, SaveFolder f);
// Extra ou-game arguments appended to every start (like a game launcher's launch options; shell-like quoting), kept in the preferences.
std::string launchOptions(const EditorContext& c);
void setLaunchOptions(EditorContext& c, const std::string& text);

// Play in Game Window: why not ("" = started, or the unsaved-changes prompt is up). `from` as Play's.
std::string playInGame(EditorContext& c, EditorContext::PlayFrom from);
// Stop Game: asks the game to end (SIGTERM); "" or why not.
std::string stopGame(EditorContext& c);
// Focus Game: asks the game to raise its window (SIGUSR1; a compositor may only flash its taskbar entry).
std::string focusGame(EditorContext& c);
// Per editor frame: notices the game's exit (told, with the log's tail on a failure), a Stop that did not end it.
void pollGameWindow(EditorContext& c);
// The command line the game is started with for `from` (tests and the panel's "Command"); "" where the target fails: why.
std::string gameCommand(EditorContext& c, EditorContext::PlayFrom from, std::vector<std::string>& out);

void registerGameWindowCommands(CommandRegistry& r);

} // namespace ou::editor
