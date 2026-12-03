// Interaction: the selected instance's gameplay wiring, read from the live engine (docs/event-graph.md
// "Interaction panel"): its script object (kind, state, trigger membership), script type chain and the vtable slots it
// implements, the instances it names or calls and those that name it, its message channels, the script events of the
// last ticks, and its trigger shape / wiring drawn in the viewport.
#include <deque>
#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/ScriptWiring.hpp"
#include "editor/Widgets.hpp"
#include "script/Vm.hpp"

namespace ou::editor {
namespace {

constexpr uint32_t kShape = 0xFF40FFFFu, kOut = 0xFF40A0FFu, kIn = 0xFFFF80C0u; // RGBA8 little-endian (ABGR)

class InteractionPanel final : public Panel {
public:
    InteractionPanel() : Panel("Interaction", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        const game::World& w = *ctx.host->world;
        bool preview = false;
        const script::Runtime& rt = ctx.scriptView(&preview);
        recordEvents(w);
        const edit::Key* k = ctx.selection.primary();
        if (!k || k->kind != edit::Kind::Intro) {
            ImGui::TextDisabled("Select a placed instance (an intro) to see its gameplay wiring.");
            return ImGui::End();
        }
        const auto uid = int32_t(k->id);
        refresh(ctx, rt);
        if (preview) ImGui::TextDisabled("Static view: the world has not ticked yet (Play / Simulate shows live state).");
        ImGui::Checkbox("Shape", &showShape);
        ImGui::SetItemTooltip("Draw the trigger volume / plane shape in the viewport (Edit and Simulate)");
        ImGui::SameLine();
        ImGui::Checkbox("Wiring lines", &showLines);
        ImGui::SetItemTooltip("Lines in the viewport to what it names (orange) and from what names it (pink)");
        const script::Object* o = rt.find(uid);
        if (!o) {
            ImGui::TextWrapped("%s has no script object: a placed instance without a script behaviour, dormant (not born "
                               "yet) or not in a loaded unit.", label(ctx, uid).c_str());
        } else {
            drawObject(ctx, rt, *o);
            if (showShape) shapeLines(*o, kShape, ctx.panelLines);
        }
        drawEdges(ctx, rt, uid);
        drawEvents(uid);
        ImGui::End();
    }

private:
    bool showShape = true, showLines = true;
    ScriptWiring wiring_;
    std::tuple<const script::Runtime*, uint64_t, size_t, size_t, uint64_t> wiredAt_{};
    struct Seen { uint64_t tick; script::Event e; };
    std::deque<Seen> events_;
    uint64_t eventsTick_ = 0;

    void refresh(EditorContext& ctx, const script::Runtime& rt) { // the wiring when the objects or the observed calls changed
        const game::World& w = *ctx.host->world;
        const auto key = std::tuple(&rt, w.unitsVersion(), rt.objects().size(), ctx.observedCalls.size(), rt.visibilityVersion());
        if (key == wiredAt_) return;
        wiredAt_ = key;
        wiring_ = scriptWiring(rt, "", ctx.observedCalls);
    }

    void recordEvents(const game::World& w) { // the last tick's events, once per tick (per frame: missed ticks are lost)
        if (w.ticks() == eventsTick_) return;
        eventsTick_ = w.ticks();
        for (const auto& e : w.script().events()) events_.push_back({w.ticks(), e});
        while (events_.size() > 512) events_.pop_front();
    }

    static std::string label(const EditorContext& ctx, int32_t uid) {
        const auto key = ctx.instances.keyForUid(uid);
        const edit::Instance* in = key ? ctx.instances.find(*key) : nullptr;
        return std::to_string(uid) + " " + (in ? in->name : std::string("(not loaded)"));
    }

    // A uid as a link: click selects it, double-click also focuses the camera on it
    static void uidButton(EditorContext& ctx, int32_t uid) {
        ImGui::PushID(uid);
        const auto key = ctx.instances.keyForUid(uid);
        ImGui::BeginDisabled(!key);
        if (ImGui::SmallButton(label(ctx, uid).c_str()) && key) {
            ctx.selection.select(*key);
            if (ImGui::GetIO().KeyShift) ctx.focusSelection();
        }
        ImGui::EndDisabled();
        if (key) ImGui::SetItemTooltip("Select (Shift: and focus)");
        else ImGui::SetItemTooltip("Not an instance of a loaded unit");
        ImGui::PopID();
    }

    void drawObject(EditorContext& ctx, const script::Runtime& rt, const script::Object& o) {
        if (ImGui::CollapsingHeader("Script object", ImGuiTreeNodeFlags_DefaultOpen) && ImGui::BeginTable("##obj", 2, ImGuiTableFlags_SizingStretchProp)) {
            textRow("Kind", "%s", kindName(o.kind));
            textRow("Unit", "%s", o.unit.c_str());
            textRow("State", "%d (%.2f s)", o.state, o.t);
            if (o.kind == script::Kind::Volume || o.kind == script::Kind::Plane)
                textRow("Lara", "%s%s", o.inside ? "inside" : "outside", o.firstIn ? ", entered this tick" : "");
            textRow("Flags", "%s%s%s%s", o.hidden ? "hidden " : "", o.dead ? "dead " : "", o.mover ? "mover " : "",
                    rt.born(o.uid) ? "born" : "");
            if (o.engagement >= 0) textRow("Engagement", "%d", o.engagement);
            if (o.joint) textRow("Joint", "%.2f (%zu ranges)", o.joint->position, o.joint->ranges.size());
            if (o.graph && o.graph->set && o.graph->set->graph) textRow("Anim graph", "state %d, transition %d", o.graph->state, o.graph->transition);
            vec3Row("Position", o.pos);
            ImGui::EndTable();
            if (!o.holds.empty()) {
                ImGui::TextUnformatted("Holds:");
                for (const int32_t h : o.holds) ImGui::SameLine(), uidButton(ctx, h);
            }
        }
        const auto chain = typeChain(o);
        if (ImGui::CollapsingHeader("Script type", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (chain.empty()) ImGui::TextDisabled("No script instance (a native behaviour only).");
            for (const auto& [id, native] : chain) ImGui::BulletText("type %u%s%s%s", id, native.empty() ? "" : " (", native.c_str(), native.empty() ? "" : ")");
            const auto slots = scriptSlots(o);
            if (!slots.empty() && ImGui::BeginTable("##slots", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Slot"), ImGui::TableSetupColumn("Meaning"), ImGui::TableSetupColumn("Function"),
                    ImGui::TableSetupColumn("Names");
                ImGui::TableHeadersRow();
                for (const auto& s : slots) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(), ImGui::Text("vt %d", s.vt);
                    ImGui::TableNextColumn(), ImGui::TextUnformatted(slotMeaning(o, s.vt));
                    ImGui::TableNextColumn(), ImGui::Text("%u #%u%s, %u arg(s)%s", s.owner, s.index, s.owner == chain.front().first ? "" : " (inherited)", s.args,
                                                          s.native ? ", native" : "");
                    ImGui::TableNextColumn();
                    for (const int32_t t : s.targets) uidButton(ctx, t), ImGui::SameLine();
                    ImGui::NewLine();
                }
                ImGui::EndTable();
            }
        }
    }

    void drawEdges(EditorContext& ctx, const script::Runtime& rt, int32_t uid) {
        const auto at = [&](int32_t u) -> std::optional<glm::vec3> {
            if (const script::Object* x = rt.find(u)) return x->pos;
            const auto key = ctx.instances.keyForUid(u);
            const edit::Instance* in = key ? ctx.instances.find(*key) : nullptr;
            return in ? std::optional(glm::vec3(in->world[3])) : std::nullopt;
        };
        const auto lineTo = [&](int32_t a, int32_t b, uint32_t c) {
            const auto pa = at(a), pb = at(b);
            if (showLines && pa && pb) ctx.panelLines.push_back({{pa->x, pa->y, pa->z}, {pb->x, pb->y, pb->z}, c});
        };
        const auto list = [&](const char* title, bool outgoing, uint32_t color) {
            size_t n = 0;
            for (const auto& e : wiring_.edges) n += (outgoing ? e.from : e.to) == uid;
            if (!ImGui::CollapsingHeader((std::string(title) + " (" + std::to_string(n) + ")###" + title).c_str(), ImGuiTreeNodeFlags_DefaultOpen)) return;
            if (!n) ImGui::TextDisabled("none");
            for (const auto& e : wiring_.edges) {
                if ((outgoing ? e.from : e.to) != uid) continue;
                ImGui::TextUnformatted(e.label().c_str());
                ImGui::SameLine();
                uidButton(ctx, outgoing ? e.to : e.from);
                lineTo(e.from, e.to, color);
            }
        };
        list("Names / calls", true, kOut);
        list("Named by", false, kIn);
        if (ImGui::CollapsingHeader("Message channels", ImGuiTreeNodeFlags_DefaultOpen)) {
            const auto it = wiring_.channels.find(uid);
            if (it == wiring_.channels.end()) {
                ImGui::TextDisabled("none");
            } else {
                for (const auto& ch : it->second) {
                    ImGui::BulletText("%s", ch.c_str());
                    ImGui::SameLine();
                    ImGui::TextDisabled("(id 0x%08X)", script::channelId(ch));
                    std::string others; // every other holder of the channel hears its messages (OnMessage, vt 0)
                    for (const auto& [u, chs] : wiring_.channels)
                        if (u != uid && chs.contains(ch)) others += (others.empty() ? "" : ", ") + std::to_string(u);
                    if (!others.empty()) ImGui::TextDisabled("    also on it: %s", others.c_str());
                }
            }
        }
    }

    void drawEvents(int32_t uid) {
        if (!ImGui::CollapsingHeader("Script events", ImGuiTreeNodeFlags_DefaultOpen)) return;
        bool any = false;
        for (auto it = events_.rbegin(); it != events_.rend(); ++it) {
            const auto& e = it->e;
            if (e.source != uid && e.target != uid) continue;
            any = true;
            ImGui::Text("tick %llu  %s  %d -> %d", (unsigned long long)it->tick, script::eventName(e.kind), e.source, e.target);
        }
        if (!any) ImGui::TextDisabled("none seen (events appear while the world ticks: Play / Simulate)");
    }
};

} // namespace

std::unique_ptr<Panel> makeInteractionPanel() { return std::make_unique<InteractionPanel>(); }

} // namespace ou::editor
