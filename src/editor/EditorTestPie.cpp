// Editor-test steps and probes for Play in Editor (EditorTest.hpp lists them; docs/pie.md).
#include <cinttypes>
#include <cstdio>
#include <algorithm>
#include <filesystem>

#include <imgui.h>

#include "editor/EditorApp.hpp"
#include "editor/LevelValidation.hpp"
#include "scene/Assets.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

std::string hex(uint64_t v) {
    char s[17];
    std::snprintf(s, sizeof s, "%016" PRIx64, v);
    return s;
}

} // namespace

static std::optional<std::string> pieStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    EditorContext& c = ctx;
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
    if (d == "runtime-select") return selectRuntimeUid(c, s["uid"].get<int32_t>()) ? "" : "no instance with uid " + std::to_string(s["uid"].get<int32_t>());
    if (d == "focus-panel") { // its tab comes to the front of its dock (screenshots)
        Panel* p = c.panel(s["panel"].get<std::string>());
        if (!p) return "no panel " + s["panel"].get<std::string>();
        p->visible = true; // a closed panel opens (it begins next frame, a new tab in front)
        ImGui::SetWindowFocus(p->id().c_str());
        return "";
    }
    if (d == "console") return c.console.execute(c, s["line"].get<std::string>()), std::string(); // a failure is probed (console.lastKind)
    if (d == "validate") return validateLevel(c), std::string();
    if (d == "validation-select") { // a Validation row clicked: the first issue of that check
        const auto it = std::ranges::find(c.validation, s["check"].get<std::string>(), &edit::Issue::check);
        if (it == c.validation.end() || !it->key || !c.instances.find(*it->key)) return "no selectable " + s["check"].get<std::string>() + " issue";
        c.selection.select(*it->key);
        return "";
    }
    if (d == "log-line") { // a stderr line as the engine would write it (status bar counters)
        if (!c.log) return "stderr is not captured";
        c.log->add(s["text"].get<std::string>());
        return "";
    }
    if (d == "open-log") return ctx.openLog(s.value("severity", std::string("error")) == "warning" ? Severity::Warning : Severity::Error), std::string();
    if (d == "trace") return c.runtime.setTracing(*c.host->world, s.value("on", true)), std::string();
    if (d == "time-scale") {
        const double t = s["scale"].get<double>();
        if (t < EditorContext::kMinTimeScale || t > EditorContext::kMaxTimeScale) return std::string("time scale out of 0.1 .. 4");
        c.timeScale = t;
        return "";
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> pieProbe(EditorContext& ctx, const std::string& name) {
    const EditorContext& c = ctx;
    const game::World& w = *c.host->world;
    if (name == "world.stateHash") return hex(w.stateHash());
    if (name == "pie.editHash") return c.lastEditHash ? nlohmann::json(hex(*c.lastEditHash)) : nlohmann::json();
    if (name == "pie.restored") return c.restored(); // Edit, and the World's stateHash is the last session's Edit world's
    if (name == "pie.session") return c.session.has_value();
    if (name == "timeScale") return c.timeScale;
    if (name == "pie.tickRate") { // ticks per second of wall time since the last mark
        const double seconds = double(SDL_GetTicksNS() - ctx.markNs) * 1e-9;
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
    // the runtime panels' sources (RuntimeLog and the World's last tick)
    if (name == "runtime.events") return c.runtime.events().size();
    if (name == "runtime.eventKinds") { // distinct event kinds seen, in first-seen order
        nlohmann::json out = nlohmann::json::array();
        for (const auto& e : c.runtime.events())
            if (const std::string k = script::eventName(e.kind); std::find(out.begin(), out.end(), k) == out.end()) out.push_back(k);
        return out;
    }
    if (name == "runtime.inside") { // the volumes Lara is in (the Triggers panel's Inside rows with Lara)
        nlohmann::json out = nlohmann::json::array();
        for (const auto& o : w.script().objects())
            if (o.inside) out.push_back(o.uid);
        return out;
    }
    // debugging and profiling (Console, Profiler, Validation, Log counters)
    if (name == "console.last") return c.console.lines().empty() ? std::string() : c.console.lines().back().text;
    if (name == "console.lastKind") {
        if (c.console.lines().empty()) return "none";
        const auto k = c.console.lines().back().kind;
        return k == Console::Line::Kind::Error ? "error" : k == Console::Line::Kind::Input ? "input" : "output";
    }
    if (name == "console.lines") return c.console.lines().size();
    if (name == "console.history") return c.console.history().size();
    if (name.starts_with("console.complete:")) return c.console.complete(c, name.substr(17));
    if (name == "validation.errors" || name == "validation.warnings") {
        const auto l = name == "validation.errors" ? edit::Issue::Level::Error : edit::Issue::Level::Warning;
        return size_t(std::ranges::count(c.validation, l, &edit::Issue::level));
    }
    if (name.starts_with("validation.count:")) // issues of one check
        return size_t(std::ranges::count(c.validation, name.substr(17), &edit::Issue::check));
    if (name.starts_with("validation.key:")) { // the first issue of a check: its instance key ("" none)
        const auto it = std::ranges::find(c.validation, name.substr(15), &edit::Issue::check);
        return it == c.validation.end() || !it->key ? std::string() : it->key->unit + "/" + it->key->local();
    }
    if (name == "log.errors" || name == "log.warnings") return c.log ? c.log->counts()[size_t(name == "log.errors" ? Severity::Error : Severity::Warning)] : 0;
    if (name == "log.focus") return c.logFocus ? int(*c.logFocus) : -1;
    if (name == "profiler.frames") return c.runtime.frames().size();
    if (name == "profiler.ticks") { // ticks summed over the frames sampled (the simulation split's source)
        uint64_t n = 0;
        for (const auto& f : c.runtime.frames()) n += f.ticks;
        return n;
    }
    if (name == "profiler.drawMs") return c.host->drawMs;
    if (name == "profiler.gpuPasses") return c.host->renderer->gpuPasses().size();
    if (name == "profiler.gpuExpected") return c.host->rendererName == "vulkan" && std::getenv("OU_VK_PRESENT_STATS") != nullptr;
    if (name == "profiler.gpuOk") return c.host->renderer->gpuPasses().empty() != (c.host->rendererName == "vulkan" && std::getenv("OU_VK_PRESENT_STATS"));
    if (name == "profiler.gpuTotalMs") {
        double t = 0;
        for (const auto& p : c.host->renderer->gpuPasses()) t += p.ms;
        return t;
    }
    if (name == "profiler.rssMB") return double(processRssBytes()) / (1024.0 * 1024.0);
    if (name == "profiler.meshes") return c.host->scene ? c.host->scene->meshes.size() : 0;
    if (name == "runtime.samples") return c.runtime.samples().size();
    if (name == "runtime.calls") return c.runtime.calls().size();
    if (name == "runtime.tracing") return c.runtime.tracing();
    if (name == "player.state") return std::string(game::stateName(w.player().state().state));
    if (name == "player.clip") return w.player().state().clip;
    if (name == "player.health") return w.health().value();
    if (name == "gameCamera.mode") return w.cameraMode();
    if (name == "gameCamera.triggers") { // the Camera panel's trigger rows (volume uids; markup blocks as -1000 - index)
        const auto& l = w.cameraTriggerList();
        return l.size() < 2 ? nlohmann::json::array() : nlohmann::json(std::vector<int32_t>(l.begin() + 1, l.end()));
    }
    if (name == "gameCamera.distance") return w.cameraDistance();
    if (name == "physics.bodies") return w.physics().bodyCount();
    if (name == "physics.active") return w.physics().activeBodyCount();
    if (name == "enemies.alive") {
        size_t n = 0;
        for (const auto& e : w.enemies().all()) n += e->alive();
        return n;
    }
    if (name == "pie.runtimeChanges") return c.runtimeChanges().size(); // what Stop and Keep would apply
    if (name == "screenshot.exists") return !c.lastScreenshot.empty() && std::filesystem::exists(c.lastScreenshot);
    if (name == "screenshot.inProject") // the last screenshot went to the open project's screenshots/
        return c.project && c.lastScreenshot.parent_path() == c.project->dir() / "screenshots";
    return std::nullopt;
}

static std::string pieCheck(const std::string& d, const nlohmann::json& s) {
    if ((d == "console" || d == "log-line") && !s.value(d == "console" ? "line" : "text", std::string()).size()) return d + " needs text";
    if (d == "runtime-select" && !(s.contains("uid") && s["uid"].is_number_integer())) return "runtime-select needs \"uid\"";
    if (d == "time-scale" && !(s.contains("scale") && s["scale"].is_number())) return "time-scale needs \"scale\" (0.1 .. 4)";
    return "";
}

// First module: play / simulate with "from" are its, tried before the core's plain ones (EditorApp::run).
const TestModuleRegistration kPieTests{{.name = "pie",
                                        .order = 100,
                                        .steps = {"restart", "time-scale", "runtime-select", "trace", "focus-panel", "console",
                                                  "validate", "log-line", "open-log", "validation-select"},
                                        .step = pieStep,
                                        .probe = pieProbe,
                                        .check = pieCheck}};

} // namespace ou::editor
