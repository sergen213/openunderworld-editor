// Enemies: every live enemy as the last tick left it (ai::Enemy: type, mode, health, where it is, what it knows of
// Lara). Enemies exist from the first tick on; in Edit the list is empty.
#include <string>

#include <glm/glm.hpp>
#include <imgui.h>

#include "editor/panels/RuntimeWidgets.hpp"
#include "game/ai/Enemy.hpp"

namespace ou::editor {
namespace {

class EnemiesPanel final : public Panel {
public:
    EnemiesPanel() : Panel("Enemies", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        runtimeHeader(ctx);
        const game::World& w = *ctx.host->world;
        const auto& all = w.enemies().all();
        size_t alive = 0;
        for (const auto& e : all) alive += e->alive();
        ImGui::Text("%zu enemies, %zu alive", all.size(), alive);
        if (all.empty() && ctx.mode == Mode::Edit) ImGui::TextDisabled("Enemies spawn with the first tick.");
        const glm::vec3 lara = w.player().state().pos;
        if (ImGui::BeginTable("##enemies", 8, kRuntimeTable)) {
            ImGui::TableSetupColumn("Uid / type"), ImGui::TableSetupColumn("Mode", ImGuiTableColumnFlags_WidthFixed, 80);
            ImGui::TableSetupColumn("In mode", ImGuiTableColumnFlags_WidthFixed, 55), ImGui::TableSetupColumn("Health", ImGuiTableColumnFlags_WidthFixed, 60);
            ImGui::TableSetupColumn("Position"), ImGui::TableSetupColumn("To Lara", ImGuiTableColumnFlags_WidthFixed, 60);
            ImGui::TableSetupColumn("Lara unseen", ImGuiTableColumnFlags_WidthFixed, 80), ImGui::TableSetupColumn("Clip");
            ImGui::TableSetupScrollFreeze(0, 1), ImGui::TableHeadersRow();
            for (const auto& e : all) {
                const game::ai::EnemyState& s = e->state();
                ImGui::TableNextRow(), ImGui::TableNextColumn();
                if (!e->alive()) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                uidCell(ctx, e->uid(), std::to_string(e->uid()) + "  " + e->type().name);
                const std::string_view mode = game::ai::modeName(s.mode);
                ImGui::TableNextColumn(), ImGui::Text("%.*s", int(mode.size()), mode.data());
                ImGui::TableNextColumn(), ImGui::Text("%.1f s", s.modeTime);
                ImGui::TableNextColumn(), ImGui::Text("%.0f", e->health());
                ImGui::TableNextColumn(), ImGui::Text("%.0f %.0f %.0f", s.pos.x, s.pos.y, s.pos.z);
                ImGui::TableNextColumn(), ImGui::Text("%.0f", glm::distance(s.pos, lara));
                ImGui::TableNextColumn(), ImGui::Text("%.1f s", s.unseenTime); // since it last perceived her
                ImGui::TableNextColumn(), ImGui::Text("%s %.2f", s.clip.c_str(), s.clipTime);
                if (!e->alive()) ImGui::PopStyleColor();
            }
            ImGui::EndTable();
        }
        ImGui::End();
    }
};

} // namespace

std::unique_ptr<Panel> makeEnemiesPanel() { return std::make_unique<EnemiesPanel>(); }

} // namespace ou::editor
