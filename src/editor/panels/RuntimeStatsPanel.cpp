// Runtime Stats: physics bodies (Jolt, all / awake), the per-tick cost of script, physics and Lara's mover
// (World::tickTimes) over recent ticks (RuntimeLog), and the effect counts (fx::System).
#include <algorithm>
#include <cfloat>
#include <deque>
#include <vector>

#include <imgui.h>

#include "editor/panels/RuntimeWidgets.hpp"
#include "fx/Fx.hpp"

namespace ou::editor {
namespace {

class RuntimeStatsPanel final : public Panel {
public:
    RuntimeStatsPanel() : Panel("Runtime Stats", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        runtimeHeader(ctx);
        const game::World& w = *ctx.host->world;
        const auto& samples = ctx.runtime.samples();
        ImGui::SeparatorText("Physics");
        ImGui::Text("Bodies %u, awake %u", w.physics().bodyCount(), w.physics().activeBodyCount());
        ImGui::SeparatorText("Tick cost (ms)");
        if (ImGui::BeginTable("##cost", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Part"), ImGui::TableSetupColumn("Last tick"), ImGui::TableSetupColumn("Average"), ImGui::TableSetupColumn("Worst");
            ImGui::TableHeadersRow();
            row("Script", w.tickTimes.scriptMs, samples, &RuntimeLog::Sample::scriptMs);
            row("Physics", w.tickTimes.physicsMs, samples, &RuntimeLog::Sample::physicsMs);
            row("Lara", w.tickTimes.playerMs, samples, &RuntimeLog::Sample::playerMs);
            ImGui::EndTable();
        }
        ImGui::TextDisabled("over the last %zu ticks seen", samples.size());
        if (!samples.empty()) { // physics + script + Lara per tick, oldest left
            plot_.clear();
            for (const auto& s : samples) plot_.push_back(float(s.scriptMs + s.physicsMs + s.playerMs));
            ImGui::PlotLines("##ms", plot_.data(), int(plot_.size()), 0, "script + physics + Lara, ms", 0.0f, FLT_MAX, {-1, 60});
        }
        ImGui::SeparatorText("Effects");
        if (const fx::System* fx = ctx.host->fx; fx && ImGui::BeginTable("##fx", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            textRow("Particles", "%zu", fx->particleCount());
            textRow("Emitters", "%zu", fx->emitterCount());
            textRow("Ribbons", "%zu", fx->ribbonCount());
            textRow("Glows", "%zu", fx->glowCount());
            textRow("Bolts", "%zu", fx->boltCount());
            textRow("Faces", "%zu", fx->faceCount());
            textRow("Filters", "%zu", fx->filterCount());
            ImGui::EndTable();
        }
        ImGui::End();
    }

private:
    std::vector<float> plot_;

    static void row(const char* name, double last, const std::deque<RuntimeLog::Sample>& samples, double RuntimeLog::Sample::*field) {
        double sum = 0, worst = 0;
        for (const auto& s : samples) sum += s.*field, worst = std::max(worst, s.*field);
        ImGui::TableNextRow();
        ImGui::TableNextColumn(), ImGui::TextUnformatted(name);
        ImGui::TableNextColumn(), ImGui::Text("%.3f", last);
        ImGui::TableNextColumn(), ImGui::Text("%.3f", samples.empty() ? 0.0 : sum / double(samples.size()));
        ImGui::TableNextColumn(), ImGui::Text("%.3f", worst);
    }
};

} // namespace

std::unique_ptr<Panel> makeRuntimeStatsPanel() { return std::make_unique<RuntimeStatsPanel>(); }

} // namespace ou::editor
