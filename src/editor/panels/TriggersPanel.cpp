// Triggers & Events: the trigger volumes Lara (or another tested instance) is in, the script events of recent ticks
// (RuntimeLog), the script failures and the optional call trace.
#include <string>
#include <vector>

#include <imgui.h>

#include "editor/panels/RuntimeWidgets.hpp"

namespace ou::editor {
namespace {

std::string objectLabel(const game::World& w, int32_t uid) {
    const script::Object* o = w.script().find(uid);
    return std::to_string(uid) + (o ? "  " + o->name : std::string());
}

class TriggersPanel final : public Panel {
public:
    TriggersPanel() : Panel("Triggers & Events", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        runtimeHeader(ctx);
        if (ImGui::BeginTabBar("##trig")) {
            if (ImGui::BeginTabItem("Inside")) inside(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Events")) events(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Failures")) failures(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Call Trace")) calls(ctx), ImGui::EndTabItem();
            ImGui::EndTabBar();
        }
        ImGui::End();
    }

private:
    char filter_[64] = "";

    void inside(EditorContext& ctx) {
        const game::World& w = *ctx.host->world;
        if (!ImGui::BeginTable("##inside", 4, kRuntimeTable)) return;
        ImGui::TableSetupColumn("Volume"), ImGui::TableSetupColumn("Unit"), ImGui::TableSetupColumn("Lara"), ImGui::TableSetupColumn("Others inside");
        ImGui::TableSetupScrollFreeze(0, 1), ImGui::TableHeadersRow();
        for (const auto& o : w.script().objects()) {
            if (!o.inside && o.holds.empty()) continue;
            ImGui::TableNextRow(), ImGui::TableNextColumn();
            uidCell(ctx, o.uid, std::to_string(o.uid) + "  " + o.name);
            ImGui::TableNextColumn(), ImGui::TextUnformatted(o.unit.c_str());
            ImGui::TableNextColumn(), ImGui::TextUnformatted(o.inside ? "inside" : "-");
            ImGui::TableNextColumn();
            std::string others;
            for (const int32_t h : o.holds) others += (others.empty() ? "" : ", ") + std::to_string(h);
            ImGui::TextUnformatted(others.empty() ? "-" : others.c_str());
        }
        ImGui::EndTable();
    }

    void events(EditorContext& ctx) {
        RuntimeLog& log = ctx.runtime;
        const game::World& w = *ctx.host->world;
        ImGui::SetNextItemWidth(160);
        ImGui::InputTextWithHint("##filter", "kind or uid", filter_, sizeof filter_);
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) log.clear();
        ImGui::SameLine();
        ImGui::TextDisabled("%zu event(s), newest first", log.events().size());
        if (!ImGui::BeginTable("##events", 4, kRuntimeTable)) return;
        ImGui::TableSetupColumn("Tick", ImGuiTableColumnFlags_WidthFixed, 60), ImGui::TableSetupColumn("Event", ImGuiTableColumnFlags_WidthFixed, 110);
        ImGui::TableSetupColumn("Source"), ImGui::TableSetupColumn("Target");
        ImGui::TableSetupScrollFreeze(0, 1), ImGui::TableHeadersRow();
        std::vector<const script::Event*> rows; // newest first, filtered; only the visible ones are drawn
        for (auto it = log.events().rbegin(); it != log.events().rend(); ++it)
            if (!filter_[0] || matches(script::eventName(it->kind), filter_) || matches(std::to_string(it->source), filter_) ||
                matches(std::to_string(it->target), filter_))
                rows.push_back(&*it);
        ImGuiListClipper clip;
        clip.Begin(int(rows.size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const script::Event& e = *rows[size_t(i)];
                ImGui::PushID(i);
                ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::Text("%llu", (unsigned long long)e.tick);
                ImGui::TableNextColumn(), ImGui::TextUnformatted(script::eventName(e.kind));
                ImGui::TableNextColumn(), uidCell(ctx, e.source, objectLabel(w, e.source), false);
                ImGui::TableNextColumn();
                if (e.target != e.source) ImGui::TextUnformatted(objectLabel(w, e.target).c_str());
                ImGui::PopID();
            }
        ImGui::EndTable();
    }

    void failures(EditorContext& ctx) {
        const auto& f = ctx.host->world->script().failures();
        if (f.empty()) return ImGui::TextDisabled("No script failures.");
        if (!ImGui::BeginTable("##failures", 3, kRuntimeTable)) return;
        ImGui::TableSetupColumn("Object", ImGuiTableColumnFlags_WidthFixed, 140), ImGui::TableSetupColumn("Failure"),
            ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed, 50);
        ImGui::TableSetupScrollFreeze(0, 1), ImGui::TableHeadersRow();
        for (const auto& [key, n] : f) {
            ImGui::TableNextRow(), ImGui::TableNextColumn();
            uidCell(ctx, key.first, objectLabel(*ctx.host->world, key.first), false);
            ImGui::TableNextColumn(), ImGui::TextWrapped("%s", key.second.c_str());
            ImGui::TableNextColumn(), ImGui::Text("%zu", n);
        }
        ImGui::EndTable();
    }

    void calls(EditorContext& ctx) {
        RuntimeLog& log = ctx.runtime;
        bool on = log.tracing();
        if (ImGui::Checkbox("Trace script calls", &on)) log.setTracing(*ctx.host->world, on);
        ImGui::SetItemTooltip("Records every script function call (caller, callee, vtable slot) while on; costs a little per call.");
        ImGui::SameLine();
        ImGui::TextDisabled("%zu call(s), newest first", log.calls().size());
        if (!ImGui::BeginTable("##calls", 4, kRuntimeTable)) return;
        ImGui::TableSetupColumn("Tick", ImGuiTableColumnFlags_WidthFixed, 60), ImGui::TableSetupColumn("From"),
            ImGui::TableSetupColumn("To"), ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 50);
        ImGui::TableSetupScrollFreeze(0, 1), ImGui::TableHeadersRow();
        const game::World& w = *ctx.host->world;
        const auto& calls = log.calls();
        ImGuiListClipper clip;
        clip.Begin(int(calls.size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const RuntimeLog::Call& c = calls[calls.size() - 1 - size_t(i)];
                ImGui::PushID(i);
                ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::Text("%llu", (unsigned long long)c.tick);
                ImGui::TableNextColumn(), ImGui::TextUnformatted(objectLabel(w, c.source).c_str());
                ImGui::TableNextColumn(), uidCell(ctx, c.target, objectLabel(w, c.target), false);
                ImGui::TableNextColumn(), ImGui::Text("vt %d", int(c.vt));
                ImGui::PopID();
            }
        ImGui::EndTable();
    }
};

} // namespace

std::unique_ptr<Panel> makeTriggersPanel() { return std::make_unique<TriggersPanel>(); }

} // namespace ou::editor
