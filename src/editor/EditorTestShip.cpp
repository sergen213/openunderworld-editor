// Probes for the edit -> save -> see it in the game flow (tests/editor/ship.json; docs/playing.md): what the running game's
// log says about its reloads. The game itself is started by the game-* steps (EditorTestGame.cpp).
#include <chrono>
#include <set>
#include <thread>

#include "editor/GameWindow.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

size_t reloadsSeen(EditorContext& c, std::set<std::string>* hashes = nullptr) {
    size_t reloads = 0;
    for (const auto& l : gameWindow(c).logTail(100000)) {
        if (l.find("reloaded at tick") == std::string::npos) continue;
        ++reloads;
        if (hashes)
            if (const auto at = l.rfind("state "); at != std::string::npos) hashes->insert(l.substr(at + 6));
    }
    return reloads;
}

// ship-wait-reloads {"n": N}: blocks (the editor frame stalls) until the running game's log shows N reloads.
std::optional<std::string> shipStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    if (d != "ship-wait-reloads") return std::nullopt;
    const size_t n = s.value("n", 1u);
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(s.value("timeoutMs", 60000));
    while (std::chrono::steady_clock::now() < end) {
        pollGameWindow(c);
        if (reloadsSeen(c) >= n) return "";
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return "the game reloaded " + std::to_string(reloadsSeen(c)) + " times, not " + std::to_string(n);
}

std::optional<nlohmann::json> shipProbe(EditorContext& c, const std::string& name) {
    if (!name.starts_with("ship.")) return std::nullopt;
    std::set<std::string> hashes; // the world's state hash after each reload: an edit that changed the world changes it
    const size_t reloads = reloadsSeen(c, &hashes);
    if (name == "ship.reloads") return reloads;
    if (name == "ship.distinctReloadStates") return hashes.size();
    return std::nullopt;
}

const TestModuleRegistration kModule{{.name = "ship", .order = 170, .steps = {"ship-wait-reloads"}, .step = shipStep, .probe = shipProbe}};

} // namespace
} // namespace ou::editor
