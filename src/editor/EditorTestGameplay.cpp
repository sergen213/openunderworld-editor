// Editor-test steps and probes for gameplay authoring (docs/event-graph.md). Graph steps edit the project's graph of
// "unit" (default: the current unit) through edit::editGraph, as the Event Graph panel does: one undo step each.
//   {"do": "graph-add-node", "type": "event.enter", "pos": [x, y], "params": {"uid": 123}}   its id: one past the highest
//   {"do": "graph-link", "from": [node, "out"], "to": [node, "in"]}
//   {"do": "graph-set-param", "node": 2, "param": "hidden", "value": true}
//   {"do": "graph-move-node", "node": 2, "pos": [x, y]} | {"do": "graph-remove-node", "node": 2}
//   {"do": "graph-tab", "tab": "Authored" | "Level wiring"}
//   {"do": "place-lara", "position": [x, y, z], "yaw": deg, "unit": "..."}  Play from here (unit frame; on the floor below)
// Probes: graph.nodes.<unit> / graph.links.<unit> (the project's), graph.fired.<unit>.<node> (runs this session),
// graph.session (session ticks), graph.flag.<name>, graph.counter.<name>, graph.trace (entries), graphfile.<unit>.nodes
// (levels/<unit>.graph.json read back; null: no file), object.<uid>.hidden | .inside | .state (the live script object;
// null: none; before the world ticked: EditorContext::scriptView's preview), wiring.edges (the current unit's), wiring.out.<uid> / wiring.in.<uid>, observedCalls.
#include <filesystem>
#include <fstream>

#include "edit/Graphs.hpp"
#include "editor/EditorApp.hpp"
#include "editor/ScriptWiring.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

namespace gg = game::graph;
namespace fs = std::filesystem;

std::optional<gg::Pin> pin(const nlohmann::json& j) {
    if (!j.is_array() || j.size() != 2 || !j[0].is_number_integer() || !j[1].is_string()) return std::nullopt;
    return gg::Pin{j[0].get<int>(), j[1].get<std::string>()};
}

std::string after(const std::string& name, const std::string& prefix) { return name.substr(prefix.size()); }

} // namespace

static std::optional<std::string> gameplayStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    EditorContext& c = ctx;
    if (d == "place-lara") {
        if (c.mode == Mode::Edit) return std::string("place-lara needs Play or Simulate");
        if (!s.contains("position") || !s["position"].is_array() || s["position"].size() != 3) return std::string("place-lara needs \"position\": [x, y, z]");
        const glm::vec3 p(s["position"][0].get<float>(), s["position"][1].get<float>(), s["position"][2].get<float>());
        c.host->playFrom(s.value("unit", c.host->world->currentUnit().data.name), game::Spawn{p, glm::radians(s.value("yaw", 0.0f))});
        return "";
    }
    if (d == "graph-tab") { // the Event Graph panel's tab, as a click on it
        c.eventGraphTab = s.value("tab", "");
        return c.eventGraphTab == "Authored" || c.eventGraphTab == "Level wiring" ? "" : "graph-tab: \"Authored\" or \"Level wiring\"";
    }
    if (!d.starts_with("graph-")) return std::nullopt;
    if (auto why = c.editBlocked(); !why.empty()) return why;
    const std::string unit = s.value("unit", c.host->world->currentUnit().data.name);
    std::function<std::string(gg::Graph&)> change;
    std::string label;
    if (d == "graph-add-node") {
        label = "Add node";
        change = [&](gg::Graph& g) -> std::string {
            if (!gg::nodeSpec(s.value("type", ""))) return "unknown node type " + s.value("type", "");
            gg::Node n = gg::makeNode(edit::nextNodeId(g), s["type"].get<std::string>());
            if (s.contains("pos")) n.pos = {s["pos"][0].get<float>(), s["pos"][1].get<float>()};
            for (const auto& [k, v] : s.value("params", nlohmann::json::object()).items()) {
                if (!n.params.contains(k)) return "no param " + k + " on " + n.type;
                n.params[k] = v;
            }
            g.nodes.push_back(std::move(n));
            return "";
        };
    } else if (d == "graph-link") {
        label = "Link";
        change = [&](gg::Graph& g) -> std::string {
            const auto from = pin(s.value("from", nlohmann::json())), to = pin(s.value("to", nlohmann::json()));
            if (!from || !to) return "graph-link needs \"from\" / \"to\": [node, \"pin\"]";
            const gg::Link l{*from, *to};
            if (auto why = gg::checkLink(g, l); !why.empty()) return why;
            g.links.push_back(l);
            return "";
        };
    } else if (d == "graph-set-param" || d == "graph-move-node" || d == "graph-remove-node") {
        label = d == "graph-set-param" ? "Set param" : d == "graph-move-node" ? "Move node" : "Delete node";
        change = [&](gg::Graph& g) -> std::string {
            const int id = s.value("node", 0);
            if (d == "graph-remove-node") return edit::removeNode(g, id) ? "" : "no node " + std::to_string(id);
            for (auto& n : g.nodes)
                if (n.id == id) {
                    if (d == "graph-move-node") return n.pos = {s["pos"][0].get<float>(), s["pos"][1].get<float>()}, "";
                    const std::string p = s.value("param", "");
                    if (!n.params.contains(p)) return "no param " + p + " on " + n.type;
                    n.params[p] = s.value("value", nlohmann::json());
                    return "";
                }
            return "no node " + std::to_string(id);
        };
    } else {
        return std::nullopt;
    }
    const auto r = edit::editGraph(*c.edits, *c.project, unit, label, change);
    return r.ok ? "" : r.error;
}

static std::optional<nlohmann::json> gameplayProbe(EditorContext& ctx, const std::string& name) {
    EditorContext& c = ctx;
    const game::World& w = *c.host->world;
    const auto& rt = c.graphRuntime;
    if (name == "graph.session") return rt.sessionTicks();
    if (name == "graph.trace") return rt.trace().size();
    if (name == "observedCalls") return c.observedCalls.size();
    if (name.starts_with("graph.flag.")) {
        const auto it = rt.flags().find(after(name, "graph.flag."));
        return it != rt.flags().end() && it->second;
    }
    if (name.starts_with("graph.counter.")) {
        const auto it = rt.counters().find(after(name, "graph.counter."));
        return it == rt.counters().end() ? 0.0 : it->second;
    }
    if (name.starts_with("graph.fired.")) { // graph.fired.<unit>.<node>
        const std::string rest = after(name, "graph.fired.");
        const size_t dot = rest.rfind('.');
        if (dot == std::string::npos) return std::nullopt;
        return rt.fired(rest.substr(0, dot), std::stoi(rest.substr(dot + 1)));
    }
    if (name.starts_with("graph.nodes.") || name.starts_with("graph.links.")) {
        if (!c.project) return nullptr;
        const gg::Graph g = edit::loadGraph(*c.project, name.substr(12));
        return name[6] == 'n' ? g.nodes.size() : g.links.size();
    }
    if (name.starts_with("graphfile.") && name.ends_with(".nodes")) {
        if (!c.project) return nullptr;
        const std::string unit = name.substr(10, name.size() - 10 - 6);
        std::ifstream f(c.project->dir() / "levels" / (unit + ".graph.json"));
        if (!f) return nullptr;
        try {
            return gg::fromJson(nlohmann::json::parse(f)).nodes.size();
        } catch (const std::exception& e) {
            return std::string("invalid: ") + e.what();
        }
    }
    if (name.starts_with("object.")) { // object.<uid>.<hidden|inside|state>
        const std::string rest = after(name, "object.");
        const size_t dot = rest.find('.');
        if (dot == std::string::npos) return std::nullopt;
        const script::Object* o = c.scriptView().find(std::stoi(rest.substr(0, dot)));
        const std::string f = rest.substr(dot + 1);
        if (!o) return nullptr;
        if (f == "hidden") return o->hidden;
        if (f == "inside") return o->inside;
        if (f == "state") return o->state;
        return std::nullopt;
    }
    if (name == "wiring.edges" || name.starts_with("wiring.out.") || name.starts_with("wiring.in.")) {
        const ScriptWiring sw = scriptWiring(c.scriptView(), w.currentUnit().data.name, c.observedCalls);
        if (name == "wiring.edges") return sw.edges.size();
        const bool out = name.starts_with("wiring.out.");
        const int32_t uid = std::stoi(name.substr(out ? 11 : 10));
        size_t n = 0;
        for (const auto& e : sw.edges) n += (out ? e.from : e.to) == uid;
        return n;
    }
    return std::nullopt;
}

const TestModuleRegistration kGameplayTests{{.name = "gameplay",
                                             .order = 530,
                                             .steps = {"graph-add-node", "graph-link", "graph-set-param", "graph-move-node",
                                                       "graph-remove-node", "graph-tab", "place-lara"},
                                             .step = gameplayStep,
                                             .probe = gameplayProbe}};

} // namespace ou::editor
