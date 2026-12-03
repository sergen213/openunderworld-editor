#include "editor/Console.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <sstream>

#include <glm/glm.hpp>
#include <imgui.h>

#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

constexpr const char* kBuiltins[] = {"help", "commands", "run", "get", "set", "tp", "cam", "stats", "clear"};

std::vector<std::string> words(const std::string& line) {
    std::istringstream in(line);
    std::vector<std::string> w;
    for (std::string s; in >> s;) w.push_back(s);
    return w;
}

bool number(const std::string& s, float& v) {
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    return ec == std::errc() && p == s.data() + s.size() && std::isfinite(v);
}

std::string fmt(const char* f, auto... a) {
    char b[256];
    std::snprintf(b, sizeof b, f, a...);
    return b;
}

void prefKeys(const nlohmann::json& j, const std::string& at, std::vector<std::string>& out) {
    for (const auto& [k, v] : j.items()) {
        out.push_back(at + "/" + k);
        if (v.is_object()) prefKeys(v, at + "/" + k, out);
    }
}

} // namespace

void Console::out(std::string text, Line::Kind k) {
    lines_.push_back({k, std::move(text)});
    while (lines_.size() > kMaxLines) lines_.pop_front();
}

bool Console::execute(EditorContext& ctx, const std::string& line) {
    const auto w = words(line);
    if (w.empty()) return true;
    out("> " + line, Line::Kind::Input);
    if (history_.empty() || history_.back() != line) history_.push_back(line);
    if (history_.size() > kMaxHistory) history_.erase(history_.begin());
    const auto fail = [&](std::string why) { return out(std::move(why), Line::Kind::Error), false; };
    const std::string& c = w[0];
    game::World& world = *ctx.host->world;

    if (c == "help") {
        out("<command id>          run a registered editor command (as menus and shortcuts do), e.g. play.simulate");
        out("run <id>              the same");
        out("commands [filter]     list command ids (words of the filter must all match)");
        out("get <pointer>         a preference, e.g. get /timeScale; get / lists everything");
        out("set <pointer> <json>  set a preference (JSON value: 1.5, true, \"text\"); saved at exit");
        out("tp <x> <y> <z> [yaw]  Play: Lara to that world point (dropped onto the floor), yaw in degrees");
        out("cam <x> <y> <z> [yaw pitch]  the editor camera to that point, angles in degrees");
        out("stats                 frame, tick, mode, unit, frame time, instances, physics, memory");
        out("clear                 empty this console");
        return true;
    }
    if (c == "clear") return clear(), true;
    if (c == "commands") {
        const std::string filter = w.size() > 1 ? w[1] : "";
        size_t n = 0;
        for (const Command& cmd : ctx.commands.all())
            if (CommandRegistry::matches(cmd, filter) || cmd.id.find(filter) != std::string::npos)
                out(fmt("%-28s %s", cmd.id.c_str(), CommandRegistry::labelNow(cmd, ctx).c_str())), ++n;
        out(fmt("%zu command(s)", n));
        return true;
    }
    if (c == "get") {
        if (w.size() != 2) return fail("usage: get <pointer>");
        const auto v = ctx.prefs.get<nlohmann::json>(w[1] == "/" ? "" : w[1], nlohmann::json());
        if (v.is_null()) return fail("no preference " + w[1]);
        return out(w[1] + " = " + v.dump()), true;
    }
    if (c == "set") {
        if (w.size() < 3) return fail("usage: set <pointer> <json value>");
        const std::string text = line.substr(line.find(w[1], line.find("set") + 3) + w[1].size());
        const auto v = nlohmann::json::parse(text, nullptr, false);
        if (v.is_discarded()) return fail("not a JSON value:" + text);
        try {
            ctx.prefs.set(w[1], v);
        } catch (const nlohmann::json::exception& e) {
            return fail(e.what());
        }
        return out(w[1] + " = " + v.dump()), true;
    }
    if (c == "tp") {
        if (ctx.mode != Mode::Play) return fail("tp needs Play (Lara is not driven in Edit / Simulate)");
        float p[4] = {0, 0, 0, glm::degrees(world.player().state().yaw)};
        if (w.size() < 4 || w.size() > 5) return fail("usage: tp <x> <y> <z> [yawDeg]");
        for (size_t i = 1; i < w.size(); ++i)
            if (!number(w[i], p[i - 1])) return fail("not a number: " + w[i]);
        const game::LoadedUnit& u = world.currentUnit(); // shortcut: Lara's unit frame; a point in another loaded unit is still placed (its offset may differ)
        ctx.host->playFrom(u.data.name, game::Spawn{glm::vec3(p[0], p[1], p[2]) - u.offset, glm::radians(p[3])});
        return out(fmt("Lara to (%.1f, %.1f, %.1f) yaw %.1f in %s (next frame)", p[0], p[1], p[2], p[3], u.data.name.c_str())), true;
    }
    if (c == "cam") {
        if (w.size() != 4 && w.size() != 6) return fail("usage: cam <x> <y> <z> [yawDeg pitchDeg]");
        float p[5] = {0, 0, 0, glm::degrees(ctx.camera.yaw), glm::degrees(ctx.camera.pitch)};
        for (size_t i = 1; i < w.size(); ++i)
            if (!number(w[i], p[i - 1])) return fail("not a number: " + w[i]);
        ctx.camera.position = {p[0], p[1], p[2]};
        ctx.camera.yaw = glm::radians(p[3]), ctx.camera.pitch = glm::radians(p[4]);
        return out(fmt("camera at (%.1f, %.1f, %.1f) yaw %.1f pitch %.1f", p[0], p[1], p[2], p[3], p[4])), true;
    }
    if (c == "stats") {
        const glm::vec3 lara = world.player().state().pos;
        out(fmt("frame %llu | tick %llu | %s | unit %s", (unsigned long long)ctx.frames, (unsigned long long)world.ticks(),
                ctx.mode == Mode::Edit ? "Edit" : ctx.mode == Mode::Play ? "Play" : "Simulate", world.currentUnit().data.name.c_str()));
        out(fmt("frame %.2f ms | draw %.2f ms | script %.3f physics %.3f Lara %.3f ms (last tick)", ImGui::GetIO().DeltaTime * 1000.0,
                ctx.host->drawMs, world.tickTimes.scriptMs, world.tickTimes.physicsMs, world.tickTimes.playerMs));
        out(fmt("instances %zu | bodies %u (awake %u) | enemies %zu | Lara (%.0f, %.0f, %.0f)", ctx.instances.all().size(),
                world.physics().bodyCount(), world.physics().activeBodyCount(), world.enemies().all().size(), lara.x, lara.y, lara.z));
        out(fmt("memory %.1f MB resident", double(processRssBytes()) / (1024.0 * 1024.0)));
        return true;
    }
    const std::string id = c == "run" ? (w.size() == 2 ? w[1] : "") : c;
    if (c == "run" && id.empty()) return fail("usage: run <command id>");
    if (!ctx.commands.find(id)) return fail("unknown command or built-in \"" + id + "\" (help lists them)");
    if (const std::string why = ctx.commands.execute(id, ctx); !why.empty()) return fail(id + ": " + why);
    return out("ran " + id), true;
}

std::vector<std::string> Console::complete(const EditorContext& ctx, const std::string& line) const {
    const auto w = words(line);
    const bool fresh = line.empty() || line.back() == ' '; // completing a new, empty word
    const size_t index = fresh ? w.size() : w.size() - 1;
    const std::string prefix = fresh ? "" : w.back();
    std::vector<std::string> pool;
    if (index == 0) {
        pool.assign(std::begin(kBuiltins), std::end(kBuiltins));
        for (const Command& c : ctx.commands.all()) pool.push_back(c.id);
    } else if (index == 1 && (w[0] == "run" || w[0] == "commands")) {
        for (const Command& c : ctx.commands.all()) pool.push_back(c.id);
    } else if (index == 1 && (w[0] == "get" || w[0] == "set")) {
        prefKeys(ctx.prefs.get<nlohmann::json>("", nlohmann::json::object()), "", pool);
    }
    std::vector<std::string> out;
    for (auto& s : pool)
        if (s.starts_with(prefix)) out.push_back(std::move(s));
    std::ranges::sort(out);
    out.erase(std::ranges::unique(out).begin(), out.end());
    return out;
}

} // namespace ou::editor
