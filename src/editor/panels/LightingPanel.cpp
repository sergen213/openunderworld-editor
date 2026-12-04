// Lighting: the loaded units' lights (scene::Environment::lights, edit::Kind::Light) with selection sync, their override
// fields (Lighting.hpp setLightField) and the editor-only preview (off / solo) and viewport shapes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/Lighting.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

constexpr float kDeg = 57.29578f;

float intensity(const float c[3]) { return std::max({c[0], c[1], c[2]}); }

class LightingPanel final : public Panel {
public:
    LightingPanel() : Panel("Lighting", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        auto& s = ctx.render.lighting;
        const auto rows = loadedLights(ctx);
        ImGui::Text("%zu lights in %zu loaded units", rows.size(), ctx.host->world->units().size());
        int shapes = int(s.shapes);
        ImGui::SetNextItemWidth(120);
        if (ImGui::Combo("Shapes", &shapes, "Off\0Selected\0All\0")) s.shapes = LightingState::Shapes(shapes);
        ImGui::SetItemTooltip("Range spheres, spot cones and direction arrows in the light's colour (grey: off)");
        ImGui::SameLine();
        ImGui::BeginDisabled(s.disabled.empty() && !s.solo);
        if (ImGui::Button("Clear preview")) clearLightPreview(ctx);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", s.disabled.empty() && !s.solo ? "No light is switched off or solo."
                                                                   : "Turn every light the preview switched off back on (the preview is editor-only, never saved)");
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##filter", "Filter lights", filter_, sizeof filter_);

        list(ctx, rows);
        ImGui::Separator();
        const edit::Key* p = ctx.selection.primary();
        const auto it = p && p->kind == edit::Kind::Light ? std::ranges::find(rows, *p, &LightRow::key) : rows.end();
        if (it == rows.end()) ImGui::TextDisabled("Select a light to edit it.");
        else details(ctx, *it);
        ImGui::End();
    }

private:
    void list(EditorContext& ctx, const std::vector<LightRow>& rows) {
        const ImGuiTableFlags f = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable;
        if (!ImGui::BeginTable("lights", 6, f, ImVec2(0, ImGui::GetContentRegionAvail().y * 0.45f))) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Light", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Type");
        ImGui::TableSetupColumn("Colour");
        ImGui::TableSetupColumn("Radius");
        ImGui::TableSetupColumn("On");
        ImGui::TableSetupColumn("Solo");
        ImGui::TableHeadersRow();
        std::vector<edit::Key> order;
        for (const auto& r : rows)
            if (matches(r.key.unit + "/" + r.key.local(), filter_)) order.push_back(r.key);
        for (const auto& r : rows) {
            const std::string name = r.key.unit + "/" + r.key.local();
            if (!matches(name, filter_)) continue;
            ImGui::PushID(name.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(name.c_str(), ctx.selection.contains(r.key), ImGuiSelectableFlags_AllowDoubleClick)) {
                const auto& io = ImGui::GetIO();
                if (io.KeyCtrl) ctx.selection.toggle(r.key);
                else if (io.KeyShift) ctx.selection.range(order, r.key);
                else ctx.selection.select(r.key);
                if (ImGui::IsMouseDoubleClicked(0)) ctx.focusSelection();
            }
            if (ctx.selection.primary() && *ctx.selection.primary() == r.key && ctx.selection.version() != scrolledTo_)
                ImGui::SetScrollHereY(), scrolledTo_ = ctx.selection.version(); // picked in the viewport / outliner
            ImGui::TableNextColumn(), ImGui::TextUnformatted(r.light.type == 1 ? "spot" : "point");
            ImGui::TableNextColumn();
            const float m = std::max(intensity(r.light.color), 1e-6f);
            ImGui::ColorButton("##c", ImVec4(r.light.color[0] / m, r.light.color[1] / m, r.light.color[2] / m, 1), ImGuiColorEditFlags_NoTooltip);
            ImGui::SameLine(), ImGui::Text("%.2f", intensity(r.light.color));
            ImGui::TableNextColumn(), ImGui::Text("%.0f", r.light.radius);
            ImGui::TableNextColumn();
            bool on = !ctx.render.lighting.disabled.contains(r.key);
            if (ImGui::Checkbox("##on", &on)) setLightOff(ctx, r.key, !on);
            ImGui::SetItemTooltip("Preview only: switch this light off in the viewport (not saved)");
            ImGui::TableNextColumn();
            bool solo = ctx.render.lighting.solo == r.key;
            if (ImGui::Checkbox("##solo", &solo)) setSoloLight(ctx, solo ? std::optional(r.key) : std::nullopt);
            ImGui::SetItemTooltip("Preview only: every other loaded light off (not saved)");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    // One field: edited in a local copy while its control is active, written as one undoable edit on release.
    void apply(EditorContext& ctx, const edit::Key& k, const char* field, nlohmann::json v) {
        if (!blocked_.empty()) ImGui::SetItemTooltip("%s", blocked_.c_str()); // why the field is disabled
        if (!ImGui::IsItemDeactivatedAfterEdit()) return;
        if (const auto why = setLightField(ctx, k, field, std::move(v)); !why.empty()) ctx.notify.error(why);
    }

    void details(EditorContext& ctx, const LightRow& r) {
        const scene::Light& l = r.light;
        if (key_ != r.key || !ImGui::IsAnyItemActive()) key_ = r.key, edit_ = l;
        const std::string blocked = ctx.editBlocked();
        blocked_ = blocked;
        ImGui::Text("%s/%s  (%s%s)", r.key.unit.c_str(), r.key.local().c_str(), l.type == 1 ? "spot" : "point", l.shadow ? ", shadow slot" : "");
        vec3RowText("Position", r.world);
        ImGui::BeginDisabled(!blocked.empty());
        float hue[3], in = intensity(edit_.color);
        for (int i = 0; i < 3; ++i) hue[i] = in > 0 ? edit_.color[i] / in : 1;
        if (ImGui::ColorEdit3("Colour", hue))
            for (int i = 0; i < 3; ++i) edit_.color[i] = hue[i] * in;
        apply(ctx, r.key, "color", {edit_.color[0], edit_.color[1], edit_.color[2]});
        if (ImGui::DragFloat("Intensity", &in, 0.01f, 0, 16, "%.3f") && in >= 0)
            for (int i = 0; i < 3; ++i) edit_.color[i] = hue[i] * in;
        apply(ctx, r.key, "color", {edit_.color[0], edit_.color[1], edit_.color[2]});
        ImGui::DragFloat("Radius", &edit_.radius, 1, 0, 1e5f, "%.1f");
        apply(ctx, r.key, "radius", edit_.radius);
        if (ImGui::Checkbox("Lit", &edit_.lit)) (void)setLightField(ctx, r.key, "lit", edit_.lit);
        ImGui::SetItemTooltip("%s", !blocked.empty() ? blocked.c_str() : "The record's lit flag: off = the light never lights anything (saved in the project)");
        if (l.type == 1) {
            float outer = edit_.coneOuter * kDeg, inner = edit_.coneInner * kDeg;
            if (ImGui::DragFloat("Outer cone", &outer, 0.2f, 0, 179, "%.1f deg")) edit_.coneOuter = outer / kDeg;
            apply(ctx, r.key, "coneOuter", edit_.coneOuter);
            if (ImGui::DragFloat("Inner cone", &inner, 0.2f, 0, 179, "%.1f deg")) edit_.coneInner = inner / kDeg;
            apply(ctx, r.key, "coneInner", edit_.coneInner);
            ImGui::DragFloat("Near width", &edit_.nearWidth, 0.5f, 0, 1e4f, "%.1f");
            ImGui::SetItemTooltip("Width of the spot's apex (a cone frustum's near end)");
            apply(ctx, r.key, "nearWidth", edit_.nearWidth);
            float d[3] = {edit_.direction[0], edit_.direction[1], edit_.direction[2]};
            if (ImGui::DragFloat3("Direction", d, 0.01f, -1, 1, "%.3f") && glm::length(glm::vec3(d[0], d[1], d[2])) > 1e-4f) {
                const glm::vec3 n = glm::normalize(glm::vec3(d[0], d[1], d[2]));
                edit_.direction[0] = n.x, edit_.direction[1] = n.y, edit_.direction[2] = n.z;
            }
            apply(ctx, r.key, "direction", {edit_.direction[0], edit_.direction[1], edit_.direction[2]});
        }
        ImGui::DragFloat("Fade distance", &edit_.fadeDistance, 10, 0, 1e6f, "%.0f");
        ImGui::SetItemTooltip("Camera distance where the light starts fading out (with Fade range > 0)");
        apply(ctx, r.key, "fadeDistance", edit_.fadeDistance);
        ImGui::DragFloat("Fade range", &edit_.fadeRange, 10, 0, 1e6f, "%.0f");
        ImGui::SetItemTooltip("Distance over which it fades to off; 0 = never fades");
        apply(ctx, r.key, "fadeRange", edit_.fadeRange);
        ImGui::BeginDisabled(l.flicker.size() != 256);
        ImGui::DragFloat("Flicker period", &edit_.flickerPeriod, 0.01f, 0, 100, "%.2f s");
        ImGui::SetItemTooltip(l.flicker.size() == 256 ? "Seconds per pass through the light's flicker table"
                                                      : "This light has no flicker table: the period has no effect");
        apply(ctx, r.key, "flickerPeriod", edit_.flickerPeriod);
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        if (!blocked.empty()) ImGui::TextDisabled("%s", blocked.c_str());
        ImGui::TextDisabled("Shadow slot, falloff curve and cookie come from the light's DTP; they are not editable.");
        ImGui::TextDisabled("Move it with the viewport gizmo (position only).");
    }

    static void vec3RowText(const char* label, glm::vec3 v) { ImGui::Text("%s  %.1f  %.1f  %.1f", label, v.x, v.y, v.z); }

    char filter_[128] = {};
    edit::Key key_;
    scene::Light edit_;
    std::string blocked_; // ctx.editBlocked() for this frame's detail fields
    uint64_t scrolledTo_ = 0;
};

} // namespace

OU_EDITOR_PANEL(LightingPanel, 1900);

} // namespace ou::editor
