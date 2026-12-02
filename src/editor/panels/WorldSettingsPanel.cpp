// World Settings: the world's state (unit, chapter, tick, loaded units) and loading a chapter start or a unit.
#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorContext.hpp"
#include "game/Progress.hpp"

namespace ou::editor {
namespace {

class WorldSettingsPanel final : public Panel {
public:
    WorldSettingsPanel() : Panel("World Settings", Slot::RightBottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        const auto& w = *ctx.host->world;
        ImGui::Text("Unit: %s", w.currentUnit().data.name.c_str());
        ImGui::Text("Chapter %d | tick %llu | %zu units loaded%s", w.chapter, (unsigned long long)w.ticks(), w.units().size(),
                    w.streaming() ? " (streaming)" : "");
        if (ImGui::CollapsingHeader("Loaded units", ImGuiTreeNodeFlags_DefaultOpen) && ImGui::BeginTable("##units", 3, ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Unit"), ImGui::TableSetupColumn("Offset"), ImGui::TableSetupColumn("Meshes"), ImGui::TableHeadersRow();
            const auto& meshes = *ctx.host->unitMeshes;
            for (size_t i = 0; i < w.units().size(); ++i) {
                const auto& u = w.units()[i];
                ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::TextUnformatted(u.data.name.c_str());
                ImGui::TableNextColumn(), ImGui::Text("%.0f %.0f %.0f", u.offset.x, u.offset.y, u.offset.z);
                ImGui::TableNextColumn(), ImGui::Text("%u", i < meshes.size() ? meshes[i].second : 0u);
            }
            ImGui::EndTable();
        }
        if (ImGui::CollapsingHeader("Load level", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::SetNextItemWidth(200);
            const auto label = [](int c) { return "Chapter " + std::to_string(c) + ": " + std::string(game::kChapters[size_t(c)].unit); };
            if (ImGui::BeginCombo("##chapter", label(chapter_).c_str())) {
                for (int c = 0; c < int(game::kChapters.size()); ++c)
                    if (ImGui::Selectable(label(c).c_str(), c == chapter_)) chapter_ = c;
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button("Start chapter")) ctx.startChapter(chapter_);
            ImGui::SetItemTooltip("New Game's chapter start: its first unit, gear and intro.");
            ImGui::SetNextItemWidth(200);
            ImGui::InputTextWithHint("##unit", "unit, e.g. l2_cliffclimb", &unit_);
            ImGui::SameLine();
            ImGui::BeginDisabled(unit_.empty());
            if (ImGui::Button("Open unit")) ctx.openLevel(unit_);
            ImGui::EndDisabled();
            ImGui::SetItemTooltip("Loads pc-w\\<unit>.drm at its player start (the log says why when it cannot).");
        }
        ImGui::End();
    }

private:
    int chapter_ = 0;
    std::string unit_;
};

} // namespace

std::unique_ptr<Panel> makeWorldSettingsPanel() { return std::make_unique<WorldSettingsPanel>(); }

} // namespace ou::editor
