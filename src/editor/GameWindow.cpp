#include "editor/GameWindow.hpp"

#include <spawn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>

#include "config/Config.hpp"
#include "editor/EditorApp.hpp"
#include "editor/RenderSettings.hpp"
#include "editor/ProjectShare.hpp"

extern char** environ;

namespace ou::editor {
namespace fs = std::filesystem;

GameWindow& gameWindow(EditorContext& c) {
    if (!c.gameWin) c.gameWin = std::make_shared<GameWindow>();
    return *c.gameWin;
}

GameWindow::~GameWindow() {
    if (state != State::Running) return;
    ::kill(pid, SIGTERM);
    for (int i = 0; i < 100 && ::waitpid(pid, nullptr, WNOHANG) == 0; ++i) usleep(20'000); // 2 s to end, then not left running
    if (::waitpid(pid, nullptr, WNOHANG) == 0) ::kill(pid, SIGKILL), ::waitpid(pid, nullptr, 0);
}

std::vector<std::string> GameWindow::logTail(size_t n) const {
    std::ifstream f(log);
    std::vector<std::string> lines;
    for (std::string l; std::getline(f, l);)
        if (!l.empty()) lines.push_back(std::move(l));
    if (lines.size() > n) lines.erase(lines.begin(), lines.end() - std::ptrdiff_t(n));
    return lines;
}

std::string GameWindow::status() const {
    switch (state) {
    case State::None: return "not started";
    case State::Running: return "running (pid " + std::to_string(pid) + ")";
    case State::Exited: return stoppedByUser ? "stopped" : "exited with code " + std::to_string(exitCode);
    }
    return "";
}

SaveFolder saveFolder(const EditorContext& c) {
    const std::string v = c.prefs.get("/gameWindow/saves", std::string("project"));
    return v == "real" ? SaveFolder::Real : v == "fresh" ? SaveFolder::Fresh : SaveFolder::Project;
}

void setSaveFolder(EditorContext& c, SaveFolder f) {
    c.prefs.set("/gameWindow/saves", f == SaveFolder::Real ? "real" : f == SaveFolder::Fresh ? "fresh" : "project");
}

std::string launchOptions(const EditorContext& c) { return c.prefs.get("/gameWindow/args", std::string()); }
void setLaunchOptions(EditorContext& c, const std::string& text) { c.prefs.set("/gameWindow/args", text); }

namespace {

// Words of `s`; single or double quotes group (no escapes).
std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    char quote = 0;
    bool any = false;
    for (const char ch : s) {
        if (quote ? ch == quote : (ch == '"' || ch == '\'')) quote = quote ? 0 : ch, any = true;
        else if (!quote && std::isspace(static_cast<unsigned char>(ch))) {
            if (any || !cur.empty()) out.push_back(std::move(cur)), cur.clear(), any = false;
        } else cur += ch;
    }
    if (any || !cur.empty()) out.push_back(std::move(cur));
    return out;
}

// ou-game beside ou-editor (an install, a build tree, an AppImage's usr/bin), else on PATH. "" none.
fs::path findGame() {
    std::error_code ec;
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    if (!ec && fs::is_regular_file(self.parent_path() / "ou-game", ec)) return self.parent_path() / "ou-game";
    if (const char* path = std::getenv("PATH"))
        for (size_t at = 0, end; at <= std::strlen(path); at = end + 1) {
            end = std::string_view(path).find(':', at);
            if (end == std::string_view::npos) end = std::strlen(path);
            const fs::path p = fs::path(std::string(path + at, end - at)) / "ou-game";
            if (end > at && fs::is_regular_file(p, ec) && ::access(p.c_str(), X_OK) == 0) return p;
        }
    return {};
}

std::string num(float v) {
    char s[32];
    std::snprintf(s, sizeof s, "%.3f", v);
    return s;
}

fs::path saveRoot(EditorContext& c) { return c.project->dir() / ".cache" / "game-saves"; }

} // namespace

std::string gameCommand(EditorContext& c, EditorContext::PlayFrom from, std::vector<std::string>& out) {
    const fs::path exe = findGame();
    if (exe.empty()) return "ou-game is not next to ou-editor or on PATH.";
    const game::World& w = *c.host->world;
    std::string unit = w.currentUnit().data.name;
    std::optional<game::Spawn> spawn = c.editUnit == unit ? c.editSpawn : std::nullopt;
    if (from != EditorContext::PlayFrom::Start) {
        const auto t = c.playTarget(from);
        if (const auto* why = std::get_if<std::string>(&t)) return *why;
        unit = std::get<0>(std::get<0>(t)), spawn = std::get<1>(std::get<0>(t));
    }
    const fs::path gameDir = c.gameDir.empty() ? c.project->gameDir() : c.gameDir;
    out = {exe.string()};
    if (std::error_code ec; fs::is_regular_file(Preferences::gameConfigPath(), ec)) out.insert(out.end(), {"--config", Preferences::gameConfigPath().string()}); // the user's controls, language, window
    out.insert(out.end(), {"--game-dir", gameDir.string(), "--project", c.project->dir().string(), "--project-watch", "--level", "pc-w\\" + unit + ".drm", "--no-movies"});
    if (spawn) {
        const float deg = spawn->yaw * 180.0f / 3.14159265358979f;
        out.insert(out.end(), {"--spawn", num(spawn->pos.x) + "," + num(spawn->pos.y) + "," + num(spawn->pos.z) + "," + num(deg)});
    }
    // the editor's own graphics, as ou-game's flags: every setting that differs from a default config
    out.insert(out.end(), {"--renderer", c.host->rendererName, "--fov", num(c.host->display().fov)});
    const config::GraphicsConfig now = currentGraphics(c), defaults;
    for (const auto flag : graphicsFlags())
        if (const std::string v = graphicsFlagValue(now, flag); !v.empty() && v != "default" && v != graphicsFlagValue(defaults, flag))
            out.insert(out.end(), {std::string(flag), v});
    if (const float b = c.host->gfx->brightness; b != 1.0f) out.insert(out.end(), {"--brightness", num(b)});
    for (auto& w : words(launchOptions(c))) out.push_back(std::move(w)); // last: they override
    return "";
}

namespace {

// Starts `cmd` as the editor's one game child (log, saves folder `dataHome` "" = the user's own); `note` is a printf format with the pid.
std::string spawn(EditorContext& c, std::vector<std::string> cmd, const std::string& dataHome, const char* note) {
    GameWindow& g = gameWindow(c);
    const fs::path logs = config::stateHome() / "openunderworld-editor" / "logs";
    std::error_code ec;
    fs::create_directories(logs, ec);
    char stamp[32];
    const std::time_t t = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&t));
    const fs::path log = logs / (std::string("game-") + stamp + "-" + std::to_string(::getpid()) + ".log");
    {
        std::ofstream l(log);
        l << "ou-editor:";
        for (const auto& a : cmd) l << ' ' << a;
        l << '\n' << (dataHome.empty() ? "saves: the user's own" : "saves: " + dataHome) << '\n';
    }
    std::vector<std::string> env;
    for (char** e = environ; *e; ++e)
        if (dataHome.empty() || !std::string_view(*e).starts_with("XDG_DATA_HOME=")) env.emplace_back(*e); // "" = the editor's own data home
    if (!dataHome.empty()) env.push_back("XDG_DATA_HOME=" + dataHome);
    std::vector<char*> argv, envp;
    for (auto& a : cmd) argv.push_back(a.data());
    for (auto& e : env) envp.push_back(e.data());
    argv.push_back(nullptr), envp.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, log.c_str(), O_WRONLY | O_APPEND, 0);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    pid_t pid = 0;
    const int err = posix_spawn(&pid, cmd[0].c_str(), &fa, nullptr, argv.data(), envp.data());
    posix_spawn_file_actions_destroy(&fa);
    if (err) return cmd[0] + ": " + std::strerror(err);
    g.state = GameWindow::State::Running, g.pid = pid, g.exitCode = 0, g.stoppedByUser = false, g.stopAsked = 0;
    g.log = log, g.command = cmd, g.saves = dataHome;
    if (const auto at = std::ranges::find(cmd, "--level"); at != cmd.end() && at + 1 != cmd.end()) g.unit = *(at + 1);
    std::fprintf(stderr, "ou-editor: game started (pid %d, log %s)\n", int(pid), log.string().c_str());
    { char m[160]; std::snprintf(m, sizeof m, note, int(pid)); c.notify.status(m); }
    return "";
}

std::string launch(EditorContext& c, EditorContext::PlayFrom from) {
    GameWindow& g = gameWindow(c);
    std::vector<std::string> cmd;
    if (auto why = gameCommand(c, from, cmd); !why.empty()) return why;
    // the game's saves: its own folder (the XDG data home it reads and writes) unless the user's are chosen
    std::string dataHome;
    if (const SaveFolder f = saveFolder(c); f != SaveFolder::Real) {
        std::error_code ec;
        if (f == SaveFolder::Fresh) fs::remove_all(saveRoot(c), ec);
        fs::create_directories(saveRoot(c), ec);
        if (ec) return saveRoot(c).string() + ": " + ec.message();
        dataHome = saveRoot(c).string();
    }
    return spawn(c, cmd, dataHome, "Started the game (pid %d); it follows this project's saves");
}

std::string blocked(EditorContext& c) {
    if (!c.project) return "Open a project first: the game plays a saved project.";
    if (c.mode != Mode::Edit) return "Stop Play / Simulate first.";
    if (gameWindow(c).state == GameWindow::State::Running) return "The game is running: Stop Game first (saving here updates it).";
    return "";
}

} // namespace

std::string playInGame(EditorContext& c, EditorContext::PlayFrom from) {
    if (auto why = blocked(c); !why.empty()) return why;
    std::vector<std::string> cmd;
    if (auto why = gameCommand(c, from, cmd); !why.empty()) return why; // refused before anything is asked or saved
    if (!c.dirty()) {
        if (!fs::exists(c.project->dir() / "project.json")) return "Save the project first (File > Save).";
        return launch(c, from);
    }
    c.prompt = EditorContext::Prompt{"Play in Game Window", c.project->name() + " has unsaved changes. The game plays what is saved.", "", false,
                                     {"Save and play", "Play last saved", "Cancel"}, [from](EditorContext& x, size_t b, const std::string&) {
                                         if (b == 0 && !x.saveProject()) return;
                                         if (b > 1) return;
                                         if (const auto why = launch(x, from); !why.empty()) x.notify.error(why);
                                     }};
    return "";
}

std::string playInstalledGame(EditorContext& c) {
    if (gameWindow(c).state == GameWindow::State::Running) return "The game is running: Stop Game first.";
    const fs::path exe = findGame();
    if (exe.empty()) return "ou-game is not next to ou-editor or on PATH.";
    std::vector<std::string> cmd{exe.string()};
    if (std::error_code ec; fs::is_regular_file(config::defaultConfigPath(), ec)) cmd.insert(cmd.end(), {"--config", config::defaultConfigPath().string()});
    const fs::path gameDir = c.gameDir.empty() && c.project ? c.project->gameDir() : c.gameDir;
    if (!gameDir.empty()) cmd.insert(cmd.end(), {"--game-dir", gameDir.string()});
    for (auto& w : words(launchOptions(c))) cmd.push_back(std::move(w)); // the launch options apply to every start
    return spawn(c, cmd, "", "Started the game (pid %d) with the launcher's project choice");
}

std::string stopGame(EditorContext& c) {
    GameWindow& g = gameWindow(c);
    if (g.state != GameWindow::State::Running) return "The game is not running.";
    g.stoppedByUser = true, g.stopAsked = Notifications::now();
    ::kill(g.pid, SIGTERM);
    return "";
}

std::string focusGame(EditorContext& c) {
    GameWindow& g = gameWindow(c);
    if (g.state != GameWindow::State::Running) return "The game is not running.";
    ::kill(g.pid, SIGUSR1);
    return "";
}

void pollGameWindow(EditorContext& c) {
    if (!c.gameWin || c.gameWin->state != GameWindow::State::Running) return;
    GameWindow& g = *c.gameWin;
    int status = 0;
    if (::waitpid(g.pid, &status, WNOHANG) == 0) {
        if (g.stopAsked > 0 && Notifications::now() - g.stopAsked > 3) ::kill(g.pid, SIGKILL); // a Stop it ignored
        return;
    }
    g.state = GameWindow::State::Exited;
    g.exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    std::fprintf(stderr, "ou-editor: game exited (%s)\n", g.status().c_str());
    if (g.stoppedByUser || g.exitCode == 0) return c.notify.status(g.stoppedByUser ? "The game was stopped." : "The game closed.");
    const auto tail = g.logTail(1);
    c.notify.error("The game " + g.status() + (tail.empty() ? "" : ": " + tail.back()) + " (log " + g.log.string() + ")");
    if (Panel* p = c.panel("Game Window")) p->visible = true;
}

void registerGameWindowCommands(CommandRegistry& r) {
    using P = EditorContext::PlayFrom;
    const auto play = [](P from) { return [from](EditorContext& c) { if (const auto why = playInGame(c, from); !why.empty()) c.notify.error(why); }; };
    r.add({"play.game", "Play in Game Window", "Play", ImGuiMod_Alt | ImGuiKey_G,
           "Starts the standalone game (ou-game) in its own window on this level, playing this project; it asks to save first. "
           "Saving in the editor while it runs updates the game in place. One game at a time.",
           blocked, play(P::Start)});
    r.add({"play.game-from-selection", "Play in Game Window from Selection", "Play", ImGuiKey_None,
           "As Play in Game Window, with Lara at the selected player start or instance, facing the editor camera's way.",
           [](EditorContext& c) { return blocked(c).empty() && !c.selection.primary() ? "Select a player start or any instance first." : blocked(c); },
           play(P::Selection)});
    r.add({"play.game-from-camera", "Play in Game Window from Here", "Play", ImGuiKey_None,
           "As Play in Game Window, with Lara on the ground below the editor camera, facing the camera's way.", blocked, play(P::Camera)});
    const auto running = [](EditorContext& c) -> std::string {
        return c.gameWin && c.gameWin->state == GameWindow::State::Running ? "" : "The game is not running.";
    };
    r.add({"play.game-stop", "Stop Game", "Play", ImGuiKey_None, "Closes the game window started from the editor.", running,
           [](EditorContext& c) { stopGame(c); }});
    r.add({"play.game-focus", "Focus Game", "Play", ImGuiKey_None,
           "Raises the game window (a window manager that refuses to let a program raise itself only flashes its taskbar entry).", running,
           [](EditorContext& c) { focusGame(c); }});
}

} // namespace ou::editor
