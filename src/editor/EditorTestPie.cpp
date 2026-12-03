// Editor-test steps and probes for Play in Editor (EditorTest.hpp lists them; docs/pie.md).
#include <cinttypes>
#include <cstdio>
#include <filesystem>

#include "editor/EditorApp.hpp"

namespace ou::editor {
namespace {

std::string hex(uint64_t v) {
    char s[17];
    std::snprintf(s, sizeof s, "%016" PRIx64, v);
    return s;
}

} // namespace

std::optional<std::string> EditorApp::pieStep(const std::string& d, const nlohmann::json& s) {
    EditorContext& c = ctx_;
    if ((d == "play" || d == "simulate") && s.contains("from")) {
        const std::string f = s["from"];
        const auto from = f == "selection" ? EditorContext::PlayFrom::Selection : f == "camera" ? EditorContext::PlayFrom::Camera : EditorContext::PlayFrom::Start;
        return c.play(d == "play" ? Mode::Play : Mode::Simulate, from);
    }
    if (d == "stop" && s.value("keep", false)) {
        if (c.mode == Mode::Edit) return std::string("not playing");
        c.stop(true);
        return "";
    }
    if (d == "restart") return c.restart();
    if (d == "time-scale") {
        const double t = s["scale"].get<double>();
        if (t < EditorContext::kMinTimeScale || t > EditorContext::kMaxTimeScale) return std::string("time scale out of 0.1 .. 4");
        c.timeScale = t;
        return "";
    }
    return std::nullopt;
}

std::optional<nlohmann::json> EditorApp::pieProbe(const std::string& name) {
    const EditorContext& c = ctx_;
    const game::World& w = *c.host->world;
    if (name == "world.stateHash") return hex(w.stateHash());
    if (name == "pie.editHash") return c.lastEditHash ? nlohmann::json(hex(*c.lastEditHash)) : nlohmann::json();
    if (name == "pie.restored") return c.restored(); // Edit, and the World's stateHash is the last session's Edit world's
    if (name == "pie.session") return c.session.has_value();
    if (name == "timeScale") return c.timeScale;
    if (name == "pie.tickRate") { // ticks per second of wall time since the last mark
        const double seconds = double(SDL_GetTicksNS() - markNs_) * 1e-9;
        return seconds > 0 ? double(w.ticks() - c.markTicks) / seconds : 0.0;
    }
    if (name.starts_with("player.") && name.size() == 8 && name[7] >= 'x' && name[7] <= 'z') return w.player().state().pos[name[7] - 'x'];
    if (name == "player.fromDistance") { // Lara to the play-from place, horizontally (-1: the session has none)
        if (!c.session || !c.session->from) return -1.0;
        return glm::distance(glm::vec2(w.player().state().pos), glm::vec2(c.session->fromWorld));
    }
    if (name == "pie.moved") return c.runtimeMoved().size(); // intros moved (> 1 unit) or turned since Play
    if (name == "pie.movedUids") return c.runtimeMoved();
    if (name == "enemies") { // the loaded enemies' uids
        nlohmann::json out = nlohmann::json::array();
        for (const auto& e : w.enemies().all()) out.push_back(e->uid());
        return out;
    }
    if (name == "pie.runtimeChanges") return c.runtimeChanges().size(); // what Stop and Keep would apply
    if (name == "screenshot.exists") return !c.lastScreenshot.empty() && std::filesystem::exists(c.lastScreenshot);
    if (name == "screenshot.inProject") // the last screenshot went to the open project's screenshots/
        return c.project && c.lastScreenshot.parent_path() == c.project->dir() / "screenshots";
    return std::nullopt;
}

} // namespace ou::editor
