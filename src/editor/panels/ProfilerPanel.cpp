// Profiler: per-frame CPU time (frame, drawFrame submission, the frame's ticks split script / physics / Lara), Vulkan
// GPU pass times (OU_VK_PRESENT_STATS), ray-tracing and scene counts, process memory.
#include <algorithm>
#include <cfloat>
#include <string>
#include <vector>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"
#include "scene/Assets.hpp"

namespace ou::editor {
namespace {

using Frame = RuntimeLog::FrameSample;

class ProfilerPanel final : public Panel {
public:
    ProfilerPanel() : Panel("Profiler", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        const auto& frames = ctx.runtime.frames();
        ImGui::Text("%zu frames", frames.size());
        if (ImGui::BeginTable("##cpu", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("CPU, ms"), ImGui::TableSetupColumn("Last"), ImGui::TableSetupColumn("Average"), ImGui::TableSetupColumn("Worst");
            ImGui::TableHeadersRow();
            row("Frame", frames, [](const Frame& f) { return f.frameMs; });
            row("Draw (submission)", frames, [](const Frame& f) { return f.drawMs; });
            row("Simulation", frames, [](const Frame& f) { return f.scriptMs + f.physicsMs + f.playerMs; });
            row("  script", frames, [](const Frame& f) { return f.scriptMs; });
            row("  physics", frames, [](const Frame& f) { return f.physicsMs; });
            row("  Lara", frames, [](const Frame& f) { return f.playerMs; });
            row("Ticks / frame", frames, [](const Frame& f) { return double(f.ticks); });
            ImGui::EndTable();
        }
        plot("##frame", "frame ms", frames, [](const Frame& f) { return f.frameMs; });
        plot("##draw", "draw ms", frames, [](const Frame& f) { return f.drawMs; });
        plot("##sim", "simulation ms", frames, [](const Frame& f) { return f.scriptMs + f.physicsMs + f.playerMs; });

        ImGui::SeparatorText("GPU");
        const auto passes = ctx.host->renderer->gpuPasses();
        if (passes.empty()) {
            ImGui::TextDisabled("No GPU pass times: Vulkan only, with OU_VK_PRESENT_STATS=1 set when the editor starts.");
        } else if (ImGui::BeginTable("##gpu", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            double total = 0;
            for (const auto& p : passes) textRow(p.name, "%.3f ms", p.ms), total += p.ms;
            textRow("total", "%.3f ms", total);
            ImGui::EndTable();
        }

        ImGui::SeparatorText("Rendering");
        const render::RtStatus rt = ctx.host->renderer->rtStatus();
        const scene::SceneData* scene = ctx.host->scene;
        if (ImGui::BeginTable("##render", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            textRow("Renderer", "%s", ctx.host->rendererName.c_str());
            textRow("Ray tracing", rt.supported ? "%s%s%s%s" : "unsupported: %s", rt.supported ? (rt.active ? "active" : "off") : rt.reason.c_str(),
                    rt.lights ? ", lights" : "", rt.gi ? ", GI" : "", rt.reflections ? ", reflections" : "");
            textRow("BLAS / instances", "%u / %u (%u geometries, %u LOD-hidden)", rt.blas, rt.instances, rt.geometries, rt.lodHidden);
            textRow("Builds", "TLAS %u builds %u updates, BLAS %u builds %u refits %u rebuilds", rt.tlasBuilds, rt.tlasUpdates, rt.blasBuilds,
                    rt.blasRefits, rt.blasRebuilds);
            if (scene)
                textRow("Resident", "%zu meshes, %zu textures, %zu materials (scene upload %llu)", scene->meshes.size(), scene->textures.size(),
                        scene->materials.size(), (unsigned long long)ctx.host->sceneVersion);
            textRow("Units / instances", "%zu loaded units, %zu instances", ctx.host->world->units().size(), ctx.instances.all().size());
            ImGui::EndTable();
        }
        ImGui::SeparatorText("Memory");
        ImGui::Text("Resident %.1f MB (process)", double(processRssBytes()) / (1024.0 * 1024.0));
        ImGui::End();
    }

private:
    std::vector<float> plot_;

    static void row(const char* name, const std::deque<Frame>& frames, auto value) {
        double sum = 0, worst = 0;
        for (const auto& f : frames) sum += value(f), worst = std::max(worst, value(f));
        ImGui::TableNextRow();
        ImGui::TableNextColumn(), ImGui::TextUnformatted(name);
        ImGui::TableNextColumn(), ImGui::Text("%.3f", frames.empty() ? 0.0 : value(frames.back()));
        ImGui::TableNextColumn(), ImGui::Text("%.3f", frames.empty() ? 0.0 : sum / double(frames.size()));
        ImGui::TableNextColumn(), ImGui::Text("%.3f", worst);
    }
    void plot(const char* id, const char* label, const std::deque<Frame>& frames, auto value) {
        plot_.clear();
        for (const auto& f : frames) plot_.push_back(float(value(f)));
        ImGui::PlotLines(id, plot_.data(), int(plot_.size()), 0, label, 0.0f, FLT_MAX, {-1, 50});
    }
};

} // namespace

std::unique_ptr<Panel> makeProfilerPanel() { return std::make_unique<ProfilerPanel>(); }

} // namespace ou::editor
