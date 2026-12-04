// Event Graph (docs/event-graph.md): two node views of a unit's gameplay logic.
//  * Authored: the project's event graph of the unit (game/EventGraph.hpp), edited here — nodes added from the right-click
//    menu, dragged, linked by dragging from an output pin to an input pin, parameters in the side bar; every change is one
//    undo step (edit::editGraph -> Commands::setGraph). While the world ticks, nodes that ran show their count and glow.
//  * Level wiring: the real wiring of the loaded units' script objects (ScriptWiring), read only; clicking a node selects
//    the instance.
#include <algorithm>
#include <deque>
#include <imgui.h>
#include <imgui_stdlib.h>

#include "edit/Graphs.hpp"
#include "editor/EditorContext.hpp"
#include "editor/ScriptWiring.hpp"
#include "editor/Themes.hpp"
#include "editor/Widgets.hpp"
#include "editor/panels/NodeCanvas.hpp"

namespace ou::editor {
namespace {

namespace gg = game::graph;
using nlohmann::json;

ImU32 categoryColor(gg::Category c) {
    switch (c) {
    case gg::Category::Event: return IM_COL32(150, 40, 40, 255);
    case gg::Category::Condition: return IM_COL32(40, 100, 150, 255);
    case gg::Category::Logic: return IM_COL32(90, 90, 110, 255);
    case gg::Category::Action: return IM_COL32(40, 120, 60, 255);
    }
    return IM_COL32(80, 80, 80, 255);
}

ImU32 wireColor(WireEdge::Kind k) {
    switch (k) {
    case WireEdge::Kind::Vtable: return IM_COL32(255, 170, 60, 255);
    case WireEdge::Kind::Link: return IM_COL32(255, 210, 120, 255);
    case WireEdge::Kind::InstanceRef: return IM_COL32(140, 200, 255, 255);
    case WireEdge::Kind::Watch: return IM_COL32(120, 255, 160, 255);
    case WireEdge::Kind::Placed: return IM_COL32(220, 160, 255, 255);
    case WireEdge::Kind::Rides: return IM_COL32(200, 200, 200, 255);
    case WireEdge::Kind::Observed: return IM_COL32(255, 90, 90, 255);
    }
    return IM_COL32(200, 200, 200, 255);
}

std::string paramText(const EditorContext& ctx, const gg::ParamSpec& p, const json& v) {
    if (p.kind == gg::ParamKind::Uid) {
        const auto key = ctx.instances.keyForUid(int32_t(v.get<int64_t>()));
        const edit::Instance* in = key ? ctx.instances.find(*key) : nullptr;
        return std::to_string(v.get<int64_t>()) + (in ? " " + in->name : "");
    }
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number_float()) {
        char b[32];
        std::snprintf(b, sizeof b, "%g", v.get<double>());
        return b;
    }
    return v.dump();
}

std::vector<std::string> inputsOf(const gg::NodeSpec& s) {
    std::vector<std::string> in;
    if (s.execIn) in.push_back("in");
    if (s.resetIn) in.push_back("reset");
    for (const auto& b : s.boolIn) in.push_back(b);
    return in;
}
std::vector<std::string> outputsOf(const gg::NodeSpec& s) {
    std::vector<std::string> out = s.execOut;
    if (s.boolOut) out.push_back("value");
    return out;
}

class EventGraphPanel final : public Panel {
public:
    EventGraphPanel() : Panel("Event Graph", Slot::Bottom) { visible = false; }

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        if (ImGui::BeginTabBar("##eg")) {
            const auto flags = [&](const char* tab) { return ctx.eventGraphTab == tab ? ImGuiTabItemFlags_SetSelected : 0; };
            const ImGuiTabItemFlags authored = flags("Authored"), wiring = flags("Level wiring");
            ctx.eventGraphTab.clear();
            if (ImGui::BeginTabItem("Authored", nullptr, authored)) drawAuthored(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Level wiring", nullptr, wiring)) drawWiring(ctx), ImGui::EndTabItem();
            ImGui::EndTabBar();
        }
        ImGui::End();
    }

private:
    // ---- authored ----
    std::string unit_;
    NodeCanvas canvas_;
    int selected_ = 0;
    std::optional<gg::Link> selectedLink_;
    int dragging_ = 0;
    glm::vec2 dragFrom_{0}, dragNode_{0};
    std::optional<gg::Pin> linking_;
    glm::vec2 addAt_{0};
    std::string activeParam_;
    json buffer_;
    std::string lastUnitShown_;

    void report(EditorContext& ctx, const edit::Result& r) { ctx.report(r); }

    std::string unitChoice(EditorContext& ctx, std::string& unit, bool all) {
        const game::World& w = *ctx.host->world;
        std::vector<std::string> units;
        if (all) units.push_back("");
        for (const auto& u : w.units()) units.push_back(u.data.name);
        if (!all && ctx.project)
            for (const auto& [u, g] : ctx.project->graphs())
                if (std::ranges::find(units, u) == units.end()) units.push_back(u);
        if (std::ranges::find(units, unit) == units.end()) unit = all ? std::string() : w.currentUnit().data.name;
        ImGui::SetNextItemWidth(220);
        if (ImGui::BeginCombo("Unit", unit.empty() ? "(all loaded)" : unit.c_str())) {
            for (const auto& u : units)
                if (ImGui::Selectable(u.empty() ? "(all loaded)" : u.c_str(), u == unit)) unit = u;
            ImGui::EndCombo();
        }
        return unit;
    }

    void drawAuthored(EditorContext& ctx) {
        if (!ctx.project) {
            ImGui::TextDisabled("Authored event graphs live in a project (File > New Project / Open Project).");
            return;
        }
        unitChoice(ctx, unit_, false);
        if (unit_ != lastUnitShown_) selected_ = 0, selectedLink_.reset(), lastUnitShown_ = unit_;
        gg::Graph g;
        try {
            g = edit::loadGraph(*ctx.project, unit_);
        } catch (const std::exception& e) {
            ImGui::TextColored(themeColour(Tone::Error), "%s", e.what());
            return;
        }
        const std::string blocked = ctx.editBlocked();
        const auto apply = [&](std::string label, const std::function<std::string(gg::Graph&)>& change) {
            if (!blocked.empty()) return ctx.notify.error(blocked), false;
            const auto r = edit::editGraph(*ctx.edits, *ctx.project, unit_, std::move(label), change);
            report(ctx, r);
            return r.ok;
        };
        ImGui::SameLine();
        ImGui::Text("%zu node(s), %zu link(s)", g.nodes.size(), g.links.size());
        ImGui::SameLine();
        if (ImGui::Button("Frame")) frameGraph(g);
        ImGui::SameLine();
        ImGui::BeginDisabled(!blocked.empty() || (!selected_ && !selectedLink_));
        if (ImGui::Button("Delete")) deleteSelected(apply);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", !blocked.empty() ? blocked.c_str() : !selected_ && !selectedLink_ ? "Select a node or link first." : "Deletes the selected node or link.");
        if (ctx.mode != Mode::Edit) {
            ImGui::SameLine();
            ImGui::TextColored(themeColour(Tone::Success), "running: session tick %llu", (unsigned long long)ctx.graphRuntime.sessionTicks());
        }
        const float side = 320;
        ImGui::BeginChild("##canvasArea", {std::max(100.0f, ImGui::GetContentRegionAvail().x - side), 0});
        drawCanvas(ctx, g, apply, blocked);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##side", {0, 0}, ImGuiChildFlags_Borders);
        drawSide(ctx, g, apply, blocked);
        ImGui::EndChild();
    }

    template <class Edit> void deleteSelected(const Edit& apply) {
        if (selected_) {
            const int id = selected_;
            if (apply("Delete node", [&](gg::Graph& gr) { return edit::removeNode(gr, id) ? "" : "no such node"; })) selected_ = 0;
        } else if (selectedLink_) {
            const gg::Link l = *selectedLink_;
            if (apply("Delete link", [&](gg::Graph& gr) { return edit::removeLink(gr, l) ? "" : "no such link"; })) selectedLink_.reset();
        }
    }

    void frameGraph(const gg::Graph& g) {
        if (g.nodes.empty()) return;
        glm::vec2 lo(1e9f), hi(-1e9f);
        for (const auto& n : g.nodes) lo = glm::min(lo, n.pos), hi = glm::max(hi, n.pos + glm::vec2(220, 120));
        canvas_.frame(lo, hi);
    }

    template <class Edit> void drawCanvas(EditorContext& ctx, const gg::Graph& g, const Edit& apply, const std::string& blocked) {
        canvas_.begin("##graph");
        ImDrawList* dl = canvas_.drawList();
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        std::map<gg::Pin, ImVec2> inPins, outPins;
        int hoveredNode = 0;
        std::optional<gg::Pin> hoveredIn, hoveredOut;
        const auto& trace = ctx.graphRuntime.trace();
        const uint64_t now = ctx.graphRuntime.sessionTicks();
        const glm::vec2 m = canvas_.mouse();
        for (const auto& n : g.nodes) {
            const gg::NodeSpec* s = gg::nodeSpec(n.type);
            if (!s) continue;
            NodeCanvas::NodeView v;
            v.title = s->label;
            v.color = categoryColor(s->category);
            v.inputs = inputsOf(*s), v.outputs = outputsOf(*s);
            for (const auto& p : s->params) v.lines.push_back(p.label + ": " + paramText(ctx, p, n.params[p.name]));
            if (!n.comment.empty()) v.lines.push_back("// " + n.comment);
            v.selected = n.id == selected_;
            if (const uint64_t f = ctx.graphRuntime.fired(unit_, n.id)) v.badge = "x" + std::to_string(f);
            v.highlight = std::ranges::any_of(trace, [&](const auto& t) { return t.unit == unit_ && t.node == n.id && t.tick + 30 >= now; });
            const glm::vec2 pos = dragging_ == n.id ? dragNode_ + (m - dragFrom_) : n.pos;
            const auto h = canvas_.node(pos, v);
            for (size_t i = 0; i < h.in.size(); ++i) inPins[{n.id, v.inputs[i]}] = h.in[i];
            for (size_t i = 0; i < h.out.size(); ++i) outPins[{n.id, v.outputs[i]}] = h.out[i];
            if (h.hovered) hoveredNode = n.id;
            if (h.inHovered >= 0) hoveredIn = gg::Pin{n.id, v.inputs[size_t(h.inHovered)]};
            if (h.outHovered >= 0) hoveredOut = gg::Pin{n.id, v.outputs[size_t(h.outHovered)]};
        }
        dl->ChannelsSetCurrent(0);
        std::optional<gg::Link> hoveredLink;
        for (const auto& l : g.links) {
            const auto a = outPins.find(l.from), b = inPins.find(l.to);
            if (a == outPins.end() || b == inPins.end()) continue;
            const bool boolLink = l.from.pin == "value";
            const bool sel = selectedLink_ && *selectedLink_ == l;
            const ImU32 c = sel ? IM_COL32(255, 160, 40, 255) : boolLink ? IM_COL32(140, 200, 255, 255) : IM_COL32(230, 230, 230, 255);
            if (canvas_.link(a->second, b->second, c, 2, boolLink) && !hoveredNode && !hoveredIn && !hoveredOut) hoveredLink = l;
        }
        if (linking_) // a link being dragged out of a pin
            if (const auto a = outPins.find(*linking_); a != outPins.end()) canvas_.link(a->second, ImGui::GetIO().MousePos, IM_COL32(255, 255, 120, 255), 2);
        dl->ChannelsMerge();
        // ---- input ----
        const bool editable = blocked.empty();
        if (canvas_.hovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (hoveredOut && editable) {
                linking_ = hoveredOut;
            } else if (hoveredNode) {
                selected_ = hoveredNode, selectedLink_.reset();
                if (editable)
                    if (const gg::Node* n = g.node(hoveredNode)) dragging_ = n->id, dragFrom_ = m, dragNode_ = n->pos;
            } else if (hoveredLink) {
                selectedLink_ = hoveredLink, selected_ = 0;
            } else if (!hoveredIn) {
                selected_ = 0, selectedLink_.reset();
            }
        }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (linking_) {
                if (hoveredIn) {
                    const gg::Link l{*linking_, *hoveredIn};
                    apply("Link", [&](gg::Graph& gr) {
                        const std::string why = gg::checkLink(gr, l);
                        if (why.empty()) gr.links.push_back(l);
                        return why;
                    });
                }
                linking_.reset();
            }
            if (dragging_) {
                const int id = std::exchange(dragging_, 0);
                const glm::vec2 to = dragNode_ + (m - dragFrom_);
                if (glm::distance(to, dragNode_) > 0.5f)
                    apply("Move node", [&](gg::Graph& gr) {
                        for (auto& n : gr.nodes)
                            if (n.id == id) return n.pos = glm::round(to), std::string();
                        return std::string("no such node");
                    });
            }
        }
        if (canvas_.hovered() && editable && (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace))) deleteSelected(apply);
        if (canvas_.rightClicked() && editable) addAt_ = m, ImGui::OpenPopup("##add");
        if (ImGui::BeginPopup("##add")) {
            ImGui::TextDisabled("Add node");
            for (const auto cat : {gg::Category::Event, gg::Category::Condition, gg::Category::Logic, gg::Category::Action})
                if (ImGui::BeginMenu(gg::categoryName(cat))) {
                    for (const auto& s : gg::nodeSpecs()) {
                        if (s.category != cat) continue;
                        if (ImGui::MenuItem(s.label.c_str())) addNode(ctx, s, addAt_, apply);
                        ImGui::SetItemTooltip("%s", s.help.c_str());
                    }
                    ImGui::EndMenu();
                }
            ImGui::EndPopup();
        }
        if (g.nodes.empty()) {
            const ImVec2 at = canvas_.toScreen({0, 0});
            dl->AddText(at, IM_COL32(150, 150, 150, 255), editable ? "Right-click to add a node; drag from an output pin to an input pin to link."
                                                                   : "Stop playing to edit the graph.");
        }
        canvas_.end();
    }

    template <class Edit> void addNode(EditorContext& ctx, const gg::NodeSpec& s, glm::vec2 at, const Edit& apply) {
        int id = 0;
        // an instance parameter starts as the selected instance
        const edit::Key* k = ctx.selection.primary();
        apply("Add " + s.label, [&](gg::Graph& gr) {
            id = edit::nextNodeId(gr);
            gg::Node n = gg::makeNode(id, s.type, glm::round(at));
            for (const auto& p : s.params)
                if (p.kind == gg::ParamKind::Uid && k && k->kind == edit::Kind::Intro) n.params[p.name] = k->id;
            gr.nodes.push_back(std::move(n));
            return std::string();
        });
        if (id) selected_ = id, selectedLink_.reset();
    }

    template <class Edit> void drawSide(EditorContext& ctx, const gg::Graph& g, const Edit& apply, const std::string& blocked) {
        const gg::Node* n = selected_ ? g.node(selected_) : nullptr;
        const gg::NodeSpec* s = n ? gg::nodeSpec(n->type) : nullptr;
        if (!n || !s) {
            ImGui::TextWrapped("Right-click the canvas to add a node. Events start flows, conditions branch (true / false), "
                               "logic gates combine conditions (a, b -> value), actions act on the world. The graph runs in "
                               "Play and Simulate, inside the tick right after the scripts.");
            ImGui::Separator();
            drawTrace(ctx);
            return;
        }
        ImGui::Text("%s  #%d", s->label.c_str(), n->id);
        ImGui::TextDisabled("%s: %s", gg::categoryName(s->category), s->help.c_str());
        ImGui::Separator();
        ImGui::BeginDisabled(!blocked.empty());
        const int nid = n->id;
        const auto setParam = [&](const gg::ParamSpec& p, json v) {
            apply("Set " + p.label, [&](gg::Graph& gr) {
                for (auto& x : gr.nodes)
                    if (x.id == nid) return x.params[p.name] = std::move(v), std::string();
                return std::string("no such node");
            });
        };
        for (const auto& p : s->params) {
            const auto tip = [&] {
                if (!blocked.empty()) ImGui::SetItemTooltip("%s", blocked.c_str());
                else if (!p.help.empty()) ImGui::SetItemTooltip("%s", p.help.c_str());
            };
            ImGui::PushID(p.name.c_str());
            const json cur = n->params[p.name];
            const std::string key = std::to_string(nid) + "/" + p.name;
            if (activeParam_ != key) buffer_ = cur;
            bool commitNow = false;
            switch (p.kind) {
            case gg::ParamKind::Bool: {
                bool b = cur.get<bool>();
                if (ImGui::Checkbox(p.label.c_str(), &b)) setParam(p, b);
                tip();
                break;
            }
            case gg::ParamKind::Choice: {
                const std::string c = cur.get<std::string>();
                if (ImGui::BeginCombo(p.label.c_str(), c.c_str())) {
                    for (const auto& o : p.choices)
                        if (ImGui::Selectable(o.c_str(), o == c)) setParam(p, o);
                    ImGui::EndCombo();
                }
                tip();
                break;
            }
            case gg::ParamKind::Int: case gg::ParamKind::Uid: {
                int v = int(buffer_.get<int64_t>());
                ImGui::SetNextItemWidth(p.kind == gg::ParamKind::Uid ? 110 : -120);
                if (ImGui::InputInt(p.label.c_str(), &v)) buffer_ = v;
                tip();
                commitNow = ImGui::IsItemDeactivatedAfterEdit();
                if (ImGui::IsItemActive()) activeParam_ = key;
                if (p.kind == gg::ParamKind::Uid) {
                    const edit::Key* k = ctx.selection.primary();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(!k || k->kind != edit::Kind::Intro);
                    if (ImGui::SmallButton("From selection")) setParam(p, k->id);
                    ImGui::SetItemTooltip("%s", !blocked.empty() ? blocked.c_str() : !k || k->kind != edit::Kind::Intro ? "Select a placed object (intro) first." : "Uses the selected object's id.");
                    ImGui::EndDisabled();
                    ImGui::TextDisabled("  %s", paramText(ctx, p, cur).c_str());
                }
                break;
            }
            case gg::ParamKind::Float: {
                double v = buffer_.get<double>();
                ImGui::SetNextItemWidth(-120);
                if (ImGui::InputDouble(p.label.c_str(), &v, 0, 0, "%.3f")) buffer_ = v;
                tip();
                commitNow = ImGui::IsItemDeactivatedAfterEdit();
                if (ImGui::IsItemActive()) activeParam_ = key;
                break;
            }
            case gg::ParamKind::Text: {
                std::string t = buffer_.get<std::string>();
                ImGui::SetNextItemWidth(-120);
                if (ImGui::InputText(p.label.c_str(), &t)) buffer_ = t;
                tip();
                commitNow = ImGui::IsItemDeactivatedAfterEdit();
                if (ImGui::IsItemActive()) activeParam_ = key;
                break;
            }
            case gg::ParamKind::Vec3: {
                float v[3] = {buffer_[0].get<float>(), buffer_[1].get<float>(), buffer_[2].get<float>()};
                ImGui::SetNextItemWidth(-120);
                if (ImGui::InputFloat3(p.label.c_str(), v)) buffer_ = json::array({v[0], v[1], v[2]});
                tip();
                commitNow = ImGui::IsItemDeactivatedAfterEdit();
                if (ImGui::IsItemActive()) activeParam_ = key;
                break;
            }
            }
            if (commitNow) {
                activeParam_.clear();
                if (buffer_ != cur) setParam(p, buffer_);
            }
            ImGui::PopID();
        }
        std::string comment = n->comment;
        if (ImGui::InputText("Comment", &comment, ImGuiInputTextFlags_EnterReturnsTrue))
            apply("Comment", [&](gg::Graph& gr) {
                for (auto& x : gr.nodes)
                    if (x.id == nid) return x.comment = comment, std::string();
                return std::string("no such node");
            });
        ImGui::SetItemTooltip("%s", !blocked.empty() ? blocked.c_str() : "Enter applies");
        if (ImGui::Button("Delete node")) deleteSelected(apply);
        ImGui::EndDisabled();
        if (!blocked.empty()) ImGui::SetItemTooltip("%s", blocked.c_str());
        ImGui::Separator();
        drawTrace(ctx);
    }

    void drawTrace(EditorContext& ctx) {
        ImGui::TextDisabled("Runtime trace (this unit, newest first)");
        int shown = 0;
        const auto& trace = ctx.graphRuntime.trace();
        for (auto it = trace.rbegin(); it != trace.rend() && shown < 40; ++it)
            if (it->unit == unit_) {
                ++shown;
                ImGui::Text("t%llu #%d %s", (unsigned long long)it->tick, it->node, it->what.c_str());
                if (ImGui::IsItemClicked()) selected_ = it->node, selectedLink_.reset();
            }
        if (!shown) ImGui::TextDisabled("nothing ran yet (Play / Simulate)");
    }

    // ---- level wiring ----
    std::string wireUnit_ = "\x01"; // "\x01": not chosen yet (the current unit then)
    NodeCanvas wireCanvas_;
    bool neighbourhood_ = false, showObserved_ = true, showLinks_ = true, showRefs_ = true, showWatch_ = true;
    std::string filter_;
    struct WireNode { int32_t uid; glm::vec2 pos; };
    std::vector<WireNode> nodes_;
    std::vector<WireEdge> edges_;
    std::string layoutKey_;
    bool frameWiring_ = true;

    void layout(EditorContext& ctx) {
        const game::World& w = *ctx.host->world;
        const edit::Key* k = ctx.selection.primary();
        const int32_t sel = k && k->kind == edit::Kind::Intro ? int32_t(k->id) : 0;
        const script::Runtime& rt = ctx.scriptView();
        const std::string key = std::to_string(uintptr_t(&rt)) + "/" + std::to_string(w.unitsVersion()) + "/" + std::to_string(rt.objects().size()) +
                                "/" + std::to_string(ctx.observedCalls.size()) + "/" + wireUnit_ + "/" + filter_ + "/" +
                                std::to_string(neighbourhood_ ? sel : 0) + std::to_string(showObserved_) + std::to_string(showLinks_) +
                                std::to_string(showRefs_) + std::to_string(showWatch_);
        if (key == layoutKey_) return;
        layoutKey_ = key, frameWiring_ = true;
        const ScriptWiring sw = scriptWiring(rt, wireUnit_, ctx.observedCalls);
        edges_.clear();
        for (const auto& e : sw.edges) {
            using K = WireEdge::Kind;
            if ((e.kind == K::Observed && !showObserved_) || ((e.kind == K::Vtable || e.kind == K::Link) && !showLinks_) ||
                (e.kind == K::InstanceRef && !showRefs_) || ((e.kind == K::Watch || e.kind == K::Placed || e.kind == K::Rides) && !showWatch_))
                continue;
            if (neighbourhood_ && sel && e.from != sel && e.to != sel) continue;
            if (!filter_.empty() && !matches(nodeName(ctx, e.from), filter_) && !matches(nodeName(ctx, e.to), filter_)) continue;
            edges_.push_back(e);
        }
        // layered: column = longest path from a node without incoming edges (cycles cut after 16 passes), row by uid
        std::map<int32_t, int> depth;
        for (const auto& e : edges_) depth.try_emplace(e.from, 0), depth.try_emplace(e.to, 0);
        for (int pass = 0; pass < 16; ++pass) {
            bool changed = false;
            for (const auto& e : edges_)
                if (depth[e.to] < depth[e.from] + 1 && depth[e.from] < 12) depth[e.to] = depth[e.from] + 1, changed = true;
            if (!changed) break;
        }
        std::map<int, int> rows;
        nodes_.clear();
        for (const auto& [uid, d] : depth) nodes_.push_back({uid, {float(d) * 300.0f, float(rows[d]++) * 110.0f}});
    }

    static std::string nodeName(const EditorContext& ctx, int32_t uid) {
        const auto key = ctx.instances.keyForUid(uid);
        const edit::Instance* in = key ? ctx.instances.find(*key) : nullptr;
        return std::to_string(uid) + " " + (in ? in->name : std::string("?"));
    }

    void drawWiring(EditorContext& ctx) {
        if (wireUnit_ == "\x01") wireUnit_ = ctx.host->world->currentUnit().data.name;
        unitChoice(ctx, wireUnit_, true);
        ImGui::SameLine(), ImGui::SetNextItemWidth(160), ImGui::InputTextWithHint("##filter", "filter", &filter_);
        ImGui::SameLine(), ImGui::Checkbox("Selection's neighbours", &neighbourhood_);
        ImGui::SameLine(), ImGui::Checkbox("Calls", &showLinks_);
        ImGui::SameLine(), ImGui::Checkbox("Refs", &showRefs_);
        ImGui::SameLine(), ImGui::Checkbox("Watch / attach", &showWatch_);
        ImGui::SameLine(), ImGui::Checkbox("Observed", &showObserved_);
        ImGui::SetItemTooltip("Virtual calls seen while the world ticked (Play / Simulate)");
        ctx.refreshInstances();
        layout(ctx);
        ImGui::SameLine();
        if (ImGui::Button("Frame")) frameWiring_ = true;
        ImGui::SameLine(), ImGui::TextDisabled("%zu objects, %zu edges", nodes_.size(), edges_.size());
        wireCanvas_.begin("##wiring");
        if (frameWiring_ && !nodes_.empty()) {
            glm::vec2 lo(1e9f), hi(-1e9f);
            for (const auto& n : nodes_) lo = glm::min(lo, n.pos), hi = glm::max(hi, n.pos + glm::vec2(240, 80));
            wireCanvas_.frame(lo, hi);
            frameWiring_ = false;
        }
        ImDrawList* dl = wireCanvas_.drawList();
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        const edit::Key* k = ctx.selection.primary();
        const int32_t sel = k && k->kind == edit::Kind::Intro ? int32_t(k->id) : 0;
        std::map<int32_t, std::pair<ImVec2, ImVec2>> pins; // uid -> (in, out)
        int32_t clicked = 0;
        const script::Runtime& rt = ctx.scriptView();
        for (const auto& n : nodes_) {
            NodeCanvas::NodeView v;
            v.title = nodeName(ctx, n.uid);
            const script::Object* o = rt.find(n.uid);
            v.lines.push_back(o ? kindName(o->kind) : "no script object");
            if (o && (o->kind == script::Kind::Volume) && o->inside) v.lines.back() += ", Lara inside";
            v.color = o ? IM_COL32(60, 80, 120, 255) : IM_COL32(70, 70, 70, 255);
            v.inputs = {"in"}, v.outputs = {"out"};
            v.selected = n.uid == sel;
            v.highlight = sel && std::ranges::any_of(edges_, [&](const WireEdge& e) { return (e.from == sel && e.to == n.uid) || (e.to == sel && e.from == n.uid); });
            const auto h = wireCanvas_.node(n.pos, v);
            pins[n.uid] = {h.in[0], h.out[0]};
            if ((h.hovered || h.inHovered >= 0 || h.outHovered >= 0) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) clicked = n.uid;
            if (h.hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) ctx.focusSelection();
        }
        dl->ChannelsSetCurrent(0);
        for (const auto& e : edges_) {
            const bool near = sel && (e.from == sel || e.to == sel);
            ImU32 c = wireColor(e.kind);
            if (sel && !near) c = (c & 0x00FFFFFF) | 0x50000000; // the selection's edges stand out
            if (wireCanvas_.link(pins[e.from].second, pins[e.to].first, c, near ? 2.5f : 1.5f, e.kind == WireEdge::Kind::Observed))
                ImGui::SetTooltip("%s -> %s: %s", nodeName(ctx, e.from).c_str(), nodeName(ctx, e.to).c_str(), e.label().c_str());
        }
        dl->ChannelsMerge();
        if (nodes_.empty())
            dl->AddText(wireCanvas_.toScreen({0, 0}), IM_COL32(150, 150, 150, 255), "No script wiring in this unit (or the filter hides it).");
        wireCanvas_.end();
        if (clicked)
            if (const auto key = ctx.instances.keyForUid(clicked)) ctx.selection.select(*key);
    }
};

} // namespace

OU_EDITOR_PANEL(EventGraphPanel, 2700);

} // namespace ou::editor
