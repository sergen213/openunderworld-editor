// Editor-test steps and probes for Play in Game Window (EditorTest.hpp; docs/play-in-game.md).
#include <algorithm>
#include <chrono>
#include <thread>

#include <SDL3/SDL.h>

#include "editor/GameWindow.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

std::string joined(const std::vector<std::string>& v, const char* sep) {
    std::string out;
    for (const auto& s : v) out += (out.empty() ? "" : sep) + s;
    return out;
}

std::optional<std::string> gameStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    using P = EditorContext::PlayFrom;
    if (d == "game-play") { // as the Play in Game Window commands: "" = started or asked (a dirty project opens the prompt)
        const std::string f = s.value("from", std::string("start"));
        return playInGame(c, f == "selection" ? P::Selection : f == "camera" ? P::Camera : P::Start);
    }
    if (d == "game-args") return setLaunchOptions(c, s.value("args", std::string())), std::string();
    if (d == "game-stop") return stopGame(c);
    if (d == "game-focus") return focusGame(c);
    if (d == "game-wait") { // blocks (the editor frame stalls) until the game's log has a line with "log", or the game exited
        const std::string want = s.value("log", std::string());
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(s.value("timeoutMs", 120000));
        GameWindow& g = gameWindow(c);
        while (std::chrono::steady_clock::now() < end) {
            pollGameWindow(c);
            for (const auto& l : g.logTail(100000))
                if (!want.empty() && l.find(want) != std::string::npos) return "";
            if (g.state != GameWindow::State::Running) return want.empty() ? "" : "the game ended (" + g.status() + ") before \"" + want + "\": " + joined(g.logTail(6), " | ");
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return "timed out waiting for \"" + want + "\": " + joined(gameWindow(c).logTail(6), " | ");
    }
    return std::nullopt;
}

std::optional<nlohmann::json> gameProbe(EditorContext& c, const std::string& name) {
    if (!name.starts_with("game.")) return std::nullopt;
    const GameWindow& g = gameWindow(c);
    if (name == "game.state") return g.state == GameWindow::State::Running ? "running" : g.state == GameWindow::State::Exited ? "exited" : "none";
    if (name == "game.exitCode") return g.exitCode;
    if (name == "game.stopped") return g.stoppedByUser;
    if (name == "game.saves") return g.saves;
    if (name.starts_with("game.argAfter:")) { // the argument after that flag in the last start ("" none)
        const auto at = std::ranges::find(g.command, name.substr(14));
        return at != g.command.end() && at + 1 != g.command.end() ? *(at + 1) : std::string();
    }
    if (name.starts_with("game.arg:")) return std::ranges::find(g.command, name.substr(9)) != g.command.end(); // the last start had this argument
    if (name == "game.command") return joined(g.command, " ");
    if (name == "game.log") return joined(g.logTail(40), "\n");
    if (name == "game.unit") return g.unit;
    if (name.starts_with("game.logCount:")) { // lines of the log holding the text
        size_t n = 0;
        for (const auto& l : g.logTail(100000)) n += l.find(name.substr(14)) != std::string::npos;
        return n;
    }
    if (name == "game.cmdline") { // the command line a Play in Game Window from the start would use ("" + the reason on failure)
        std::vector<std::string> cmd;
        const std::string why = gameCommand(c, EditorContext::PlayFrom::Start, cmd);
        return why.empty() ? joined(cmd, " ") : "error: " + why;
    }
    return std::nullopt;
}

const TestModuleRegistration kModule{{.name = "game", .order = 150, .steps = {"game-args", "game-play", "game-stop", "game-focus", "game-wait"},
                                      .step = gameStep, .probe = gameProbe}};

} // namespace
} // namespace ou::editor
