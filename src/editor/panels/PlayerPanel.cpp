// Player: Lara as the last tick left her (game::PlayerState, World::health, the chart driver's state).
#include <cmath>
#include <string>

#include <glm/glm.hpp>
#include <imgui.h>

#include "editor/panels/RuntimeWidgets.hpp"

namespace ou::editor {
namespace {

class PlayerPanel final : public Panel {
public:
    PlayerPanel() : Panel("Player", Slot::RightBottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        runtimeHeader(ctx);
        const game::World& w = *ctx.host->world;
        const game::PlayerState& s = w.player().state();
        if (ImGui::BeginTable("##player", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed, 110);
            textRow("State", "%.*s", int(game::stateName(s.state).size()), game::stateName(s.state).data());
            textRow("Clip", "%s", s.clip.empty() ? "-" : s.clip.c_str());
            textRow("Clip time", "%.3f s (x%.2f%s)", s.clipTime, s.clipRate, s.loop ? ", loops" : "");
            if (!s.clipMix.empty()) textRow("Mixing from", "%s (%.2f)", s.clipMix.c_str(), s.mix);
            if (const game::PlayerDriver* d = w.playerDriver()) {
                const int chart = d->chartState();
                if (chart >= 0) textRow("Chart state", "S%d", chart);
                else textRow("Chart state", "%s", "chart loaded, not driving her");
            } else {
                textRow("Chart state", "%s", "off (--traversal chart drives it)");
            }
            vec3Row("Position", s.pos);
            vec3Row("Velocity", s.vel);
            textRow("Speed", "%.1f u/s (horizontal %.1f)", glm::length(s.vel), glm::length(glm::vec2(s.vel)));
            textRow("Yaw / pitch", "%.1f / %.1f deg", glm::degrees(s.yaw), glm::degrees(s.pitch));
            textRow("Health", "%.0f / %.0f%s", w.health().value(), w.health().max(), w.health().dead() ? " (dead)" : "");
            textRow("Unit", "%s", w.currentUnit().data.name.c_str());
            textRow("Water", s.water >= 0 ? "markup %d%s, air %.0f%%" : "-", s.water, w.submerged() ? ", head under" : "", w.air() * 100);
            if (s.ledge >= 0) textRow("Ledge", "markup %d seg %d at %.1f (side %+.0f)", s.ledge, s.ledgeSeg, s.ledgeT, s.ledgeSide);
            else textRow("Ledge", "%s", "-");
            if (s.climbHold >= 0) textRow("Climb hold", "markup %d, stance %u", s.climbHold, unsigned(s.climbStance));
            textRow("Fall", "started at z %.0f, last landing %.0f", s.fallStartZ, s.fallHeight);
            if (s.grappleUid) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(), ImGui::TextUnformatted("Grapple");
                ImGui::TableNextColumn(), uidCell(ctx, s.grappleUid, "intro " + std::to_string(s.grappleUid) + ", rope " + std::to_string(int(s.ropeLength)), false);
            }
            textRow("Sprint used", "%.2f s", s.sprintUsed);
            ImGui::EndTable();
        }
        if (!s.blendClips.empty() && ImGui::CollapsingHeader("Blend layers", ImGuiTreeNodeFlags_DefaultOpen) &&
            ImGui::BeginTable("##blend", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Clip"), ImGui::TableSetupColumn("Weight", ImGuiTableColumnFlags_WidthFixed, 70);
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < s.blendClips.size(); ++i)
                textRow(s.blendClips[i].c_str(), "%.3f", i < s.blendWeights.size() ? s.blendWeights[i] : 0.0f);
            ImGui::EndTable();
        }
        ImGui::End();
    }
};

} // namespace

std::unique_ptr<Panel> makePlayerPanel() { return std::make_unique<PlayerPanel>(); }

} // namespace ou::editor
