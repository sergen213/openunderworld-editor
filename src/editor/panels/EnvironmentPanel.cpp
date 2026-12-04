// Environment: a loaded unit's render settings (scene::Environment: fog, under-water fog, ambient, sun, sun shadows),
// edited through the unit's environment override (Lighting.hpp setEnvironmentField). A drag previews on the frame's
// unit look (environmentPreview); the release writes one undoable edit and re-decodes the unit.
#include <algorithm>
#include <cmath>
#include <string>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/Lighting.hpp"

namespace ou::editor {
namespace {

constexpr float kDeg = 57.29578f;

class EnvironmentPanel final : public Panel {
public:
    EnvironmentPanel() : Panel("Environment", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        const auto& units = ctx.host->world->units();
        const std::string current = ctx.host->world->currentUnit().data.name;
        if (std::ranges::none_of(units, [&](const auto& u) { return u.data.name == unit_; })) unit_ = current;
        if (ImGui::BeginCombo("Unit", unit_.c_str())) {
            for (const auto& u : units)
                if (ImGui::Selectable(u.data.name.c_str(), u.data.name == unit_)) unit_ = u.data.name;
            ImGui::EndCombo();
        }
        const formats::Unit* u = effectiveUnit(ctx, unit_);
        if (!u || !u->environment.valid) {
            ImGui::TextDisabled("This unit has no render settings record.");
            return ImGui::End();
        }
        const auto& env = u->environment;
        auto& s = ctx.render.lighting;
        if (!ImGui::IsAnyItemActive()) {
            edit_ = formats::EnvironmentValues::of(env);
            if (previewing_) s.preview.reset(), previewing_ = false; // a drag left without a release
        }
        const std::string blocked = ctx.editBlocked();
        const bool overridden = ctx.project && ctx.project->find(unit_) &&
                                !ctx.project->find(unit_)->get("environment", "values").is_null();
        ImGui::BeginDisabled(!blocked.empty() || !overridden);
        if (ImGui::Button("Reset to the unit's own")) report(ctx, setEnvironmentField(ctx, unit_, "", nullptr));
        ImGui::SetItemTooltip("%s", !blocked.empty() ? blocked.c_str() : !overridden ? "Not overridden: these are the unit's own values." : "Drops the project's override of this unit's render settings.");
        ImGui::EndDisabled();
        ImGui::SameLine(), ImGui::TextDisabled(overridden ? "(overridden)" : "(the game's values)");
        if (unit_ != current) ImGui::TextDisabled("The viewport previews drags for the current unit (%s) only.", current.c_str());

        why_ = blocked;
        ImGui::BeginDisabled(!blocked.empty());
        if (ImGui::CollapsingHeader("Fog", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::ColorEdit3("Colour##fog", edit_.fogColor.data());
            field(ctx, "fogColor");
            ImGui::DragFloat("Near##fog", &edit_.fogNear, 10, 0, 1e6f, "%.0f");
            field(ctx, "fogNear");
            ImGui::DragFloat("Far##fog", &edit_.fogFar, 10, 0, 1e6f, "%.0f");
            field(ctx, "fogFar");
        }
        if (ImGui::CollapsingHeader("Under-water fog")) {
            ImGui::ColorEdit3("Colour##wfog", edit_.waterFogColor.data());
            field(ctx, "waterFogColor");
            ImGui::DragFloat("Near##wfog", &edit_.waterFogNear, 10, 0, 1e6f, "%.0f");
            field(ctx, "waterFogNear");
            ImGui::DragFloat("Far##wfog", &edit_.waterFogFar, 10, 0, 1e6f, "%.0f");
            field(ctx, "waterFogFar");
        }
        if (ImGui::CollapsingHeader("Ambient", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::ColorEdit3("Ambient", edit_.ambient.data(), ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
            field(ctx, "ambient");
        }
        if (ImGui::CollapsingHeader("Sun", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::BeginDisabled(!env.sun);
            if (why_.empty() && !env.sun) why_ = "This unit has no sun record.";
            const glm::vec3 to = -glm::vec3(edit_.sunDirection[0], edit_.sunDirection[1], edit_.sunDirection[2]); // toward the sun
            float azEl[2] = {std::atan2(to.y, to.x) * kDeg, std::asin(std::clamp(to.z / std::max(glm::length(to), 1e-6f), -1.0f, 1.0f)) * kDeg};
            if (ImGui::DragFloat2("Azimuth / elevation", azEl, 0.25f, -180, 180, "%.1f deg")) {
                const float az = azEl[0] / kDeg, el = std::clamp(azEl[1], -90.0f, 90.0f) / kDeg;
                edit_.sunDirection = {-std::cos(el) * std::cos(az), -std::cos(el) * std::sin(az), -std::sin(el)};
            }
            field(ctx, "sunDirection");
            ImGui::ColorEdit3("Colour##sun", edit_.sunColor.data(), ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
            ImGui::SetItemTooltip("Colour x intensity");
            field(ctx, "sunColor");
            ImGui::EndDisabled();
            why_ = blocked;
            if (!env.sun) ImGui::TextDisabled("This unit has no sun record.");
        }
        if (ImGui::CollapsingHeader("Sun shadows")) {
            for (int i = 0; i < 4; ++i) {
                const float lo = i ? edit_.pssmSplits[size_t(i - 1)] : 0.0f, hi = i < 3 ? edit_.pssmSplits[size_t(i + 1)] : 1.0f;
                const std::string label = "Split " + std::to_string(i + 1);
                ImGui::SliderFloat(label.c_str(), &edit_.pssmSplits[size_t(i)], lo, hi, "%.4f", ImGuiSliderFlags_Logarithmic);
                ImGui::SetItemTooltip("Cascade %d's far end as a fraction of the far plane (between its neighbours)", i + 1);
                field(ctx, ("pssmSplits/" + std::to_string(i)).c_str());
            }
            ImGui::DragFloat("Depth bias", &edit_.shadowBias[0], 1e-6f, 0, 0.01f, "%.7f");
            field(ctx, "shadowBias/0");
            ImGui::DragFloat("Slope bias", &edit_.shadowBias[1], 0.01f, 0, 16, "%.2f");
            field(ctx, "shadowBias/1");
            ImGui::DragFloat("Far plane", &edit_.farPlane, 10, 0, 1e7f, "%.0f");
            ImGui::SetItemTooltip("The camera's far plane the splits are fractions of; 0 = unknown (the engine's default)");
            field(ctx, "farPlane");
        }
        ImGui::EndDisabled();
        if (!blocked.empty()) ImGui::TextDisabled("%s", blocked.c_str());
        if (ImGui::CollapsingHeader("Sky")) {
            const auto it = std::ranges::find(units, unit_, [](const auto& lu) { return lu.data.name; });
            ImGui::Text("Sky dome: %s", it->data.skyObject.empty() ? "(keeps the current one)" : it->data.skyObject.c_str());
            ImGui::Text("Sun cookie texture: %u   Screen filter DTP: %u", env.sunCookie, env.filter);
            ImGui::TextDisabled("The dome, cookie and filter come from the unit's data; they are not editable.");
            ImGui::TextDisabled("Time of day and brightness (exposure): the Rendering panel.");
        }
        ImGui::End();
    }

private:
    // After a control: while active its values preview; on release one undoable edit of `pointer` (below "values").
    void field(EditorContext& ctx, const char* pointer) {
        auto& s = ctx.render.lighting;
        if (!why_.empty()) ImGui::SetItemTooltip("%s", why_.c_str());
        if (ImGui::IsItemActive()) s.preview = edit_, s.previewUnit = unit_, previewing_ = true;
        if (!ImGui::IsItemDeactivatedAfterEdit()) return;
        s.preview.reset(), previewing_ = false;
        report(ctx, setEnvironmentField(ctx, unit_, pointer, environmentJson(edit_).at(nlohmann::json::json_pointer("/" + std::string(pointer)))));
    }
    static void report(EditorContext& ctx, const std::string& why) {
        if (!why.empty()) ctx.notify.error(why);
    }

    std::string unit_;
    std::string why_; // why the fields are disabled now (their tooltip)
    formats::EnvironmentValues edit_;
    bool previewing_ = false; // s.preview is this panel's drag
};

} // namespace

OU_EDITOR_PANEL(EnvironmentPanel, 2000);

} // namespace ou::editor
