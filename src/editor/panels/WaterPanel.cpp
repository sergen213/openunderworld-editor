// Water: the loaded units' water volumes (Water.hpp) with selection sync, their override fields, the viewport shapes,
// and the Enhanced water look (the graphics settings, applied like the Rendering panel) plus its debug views.
#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/RenderSettings.hpp"
#include "editor/Water.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

constexpr const char* kDebug[]{"Off (the game's, F7)", "Normals", "Water depth", "Reflection hits", "Sun glint", "Fresnel", "Wave field"};

class WaterPanel final : public Panel {
public:
    WaterPanel() : Panel("Water", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        auto& s = ctx.render.water;
        const auto rows = loadedWater(ctx);
        ImGui::Text("%zu water volumes in the loaded units", rows.size());
        int shapes = int(s.shapes);
        ImGui::SetNextItemWidth(120);
        if (ImGui::Combo("Shapes", &shapes, "Off\0Selected\0All\0")) s.shapes = WaterViewState::Shapes(shapes);
        ImGui::SetItemTooltip("Volume box (blue), surface (cyan), current from source to sink (orange)");
        look(ctx);
        list(ctx, rows);
        ImGui::Separator();
        const edit::Key* p = ctx.selection.primary();
        const auto it = p ? std::ranges::find(rows, *p, &WaterRow::key) : rows.end();
        if (it == rows.end()) ImGui::TextDisabled("Select a water volume to edit it.");
        else details(ctx, *it);
        ImGui::End();
    }

private:
    void look(EditorContext& ctx) {
        if (!ImGui::CollapsingHeader("Look (Enhanced water)")) return;
        const auto combo = [&](const char* label, const char* flag, std::initializer_list<std::pair<const char*, const char*>> items, const std::string& why) {
            const std::string cur = graphicsFlagValue(currentGraphics(ctx), flag);
            const auto sel = std::ranges::find(items, std::string_view(cur), [](const auto& i) { return std::string_view(i.first); });
            ImGui::BeginDisabled(!why.empty());
            if (ImGui::BeginCombo(label, sel != items.end() ? sel->second : cur.c_str())) {
                for (const auto& [value, name] : items)
                    if (ImGui::Selectable(name, cur == value)) {
                        auto g = currentGraphics(ctx);
                        std::string e = setGraphicsFlag(g, flag, value);
                        if (e.empty()) e = applyGraphics(ctx, g);
                        if (!e.empty()) ctx.notify.error(e);
                    }
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            if (!why.empty()) ImGui::SetItemTooltip("%s", why.c_str());
        };
        combo("Water", "--water", {{"auto", "Auto"}, {"original", "Original"}, {"enhanced", "Enhanced"}}, "");
        const std::string enh = waterDebugUnavailable(ctx);
        combo("Detail", "--water-detail", {{"auto", "Auto"}, {"standard", "Standard"}, {"high", "High"}}, enh);
        combo("Colour", "--water-color",
              {{"auto", "Auto (per chapter)"}, {"original", "Original (the unit's)"}, {"emerald", "Emerald"}, {"coral_lagoon", "Coral lagoon"},
               {"pelagic_cobalt", "Pelagic cobalt"}, {"mineral_jade", "Mineral jade"}, {"subpolar_slate", "Subpolar slate"}, {"clear", "Clear (pool)"}},
              enh);
        combo("Open sea", "--ocean", {{"fft", "FFT ocean"}, {"procedural", "Procedural (afl_ext)"}}, enh);
        ImGui::BeginDisabled(!enh.empty());
        ImGui::Combo("Debug view", &ctx.render.water.debug, kDebug, IM_ARRAYSIZE(kDebug));
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", enh.empty() ? "Enhanced water's debug views, editor viewport only" : enh.c_str());
    }

    void list(EditorContext& ctx, const std::vector<WaterRow>& rows) {
        const ImGuiTableFlags f = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable;
        if (!ImGui::BeginTable("water", 5, f, ImVec2(0, ImGui::GetContentRegionAvail().y * 0.35f))) return;
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Volume", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Surface z");
        ImGui::TableSetupColumn("Size");
        ImGui::TableSetupColumn("Waves");
        ImGui::TableSetupColumn("Current");
        ImGui::TableHeadersRow();
        for (const auto& r : rows) {
            const std::string name = r.key.unit + "/" + r.key.local() + (r.overridden ? " *" : "");
            ImGui::PushID(name.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(name.c_str(), ctx.selection.contains(r.key), ImGuiSelectableFlags_AllowDoubleClick)) {
                if (ImGui::GetIO().KeyCtrl) ctx.selection.toggle(r.key);
                else ctx.selection.select(r.key);
                if (ImGui::IsMouseDoubleClicked(0)) ctx.focusSelection();
            }
            ImGui::TableNextColumn(), ImGui::Text("%.1f", r.max.z);
            ImGui::TableNextColumn(), ImGui::Text("%.0f x %.0f x %.0f", 2 * r.half.x, 2 * r.half.y, 2 * r.half.z);
            ImGui::TableNextColumn(), ImGui::TextUnformatted(r.waves ? "yes" : "-");
            ImGui::TableNextColumn(), ImGui::TextUnformatted(r.flow ? "yes" : "-");
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    void apply(EditorContext& ctx, const WaterRow& r, std::string field, nlohmann::json v) {
        if (!why_.empty()) ImGui::SetItemTooltip("%s", why_.c_str()); // why the field is disabled
        if (!ImGui::IsItemDeactivatedAfterEdit()) return;
        if (const auto why = setWaterField(ctx, r, field, std::move(v)); !why.empty()) ctx.notify.error(why);
    }

    void details(EditorContext& ctx, const WaterRow& r) {
        ImGui::Text("%s/%s%s", r.key.unit.c_str(), r.key.local().c_str(), r.overridden ? "  (overridden)" : "");
        ImGui::Text("World box %.0f %.0f %.0f .. %.0f %.0f %.0f", r.min.x, r.min.y, r.min.z, r.max.x, r.max.y, r.max.z);
        if (!r.values) {
            ImGui::TextDisabled("This volume's intro data cannot be read: not editable.");
            return;
        }
        if (key_ != r.key || !ImGui::IsAnyItemActive()) key_ = r.key, edit_ = *r.values;
        const std::string blocked = ctx.editBlocked();
        why_ = blocked;
        ImGui::BeginDisabled(!blocked.empty());
        float surface = edit_.depth > 0 ? r.min.z + edit_.depth : r.min.z + 2 * edit_.halfExtents[2];
        if (ImGui::DragFloat("Surface z", &surface, 1, r.min.z + 1, r.min.z + 1e5f, "%.1f")) edit_.depth = std::max(surface - r.min.z, 0.0f);
        ImGui::SetItemTooltip("World height of the rest surface: the volume's depth over its bottom (+0x34; 0 = the box top)");
        apply(ctx, r, "depth", edit_.depth);
        ImGui::DragFloat3("Half extents", edit_.halfExtents.data(), 1, 0, 1e6f, "%.1f");
        ImGui::SetItemTooltip("The box's half size in its own frame (move and turn it with the gizmo: it is the intro)");
        apply(ctx, r, "halfExtents", edit_.halfExtents);
        if (ImGui::Checkbox("Sea waves", &edit_.waves)) report(ctx, setWaterField(ctx, r, "waves", edit_.waves));
        if (!blocked.empty()) ImGui::SetItemTooltip("%s", blocked.c_str());
        ImGui::BeginDisabled(!edit_.waves);
        if (why_.empty() && !edit_.waves) why_ = "Turn on Sea waves first.";
        ImGui::DragFloat("Wave scale", &edit_.waveScale, 0.1f, 0, 1e4f, "%.2f");
        apply(ctx, r, "waveScale", edit_.waveScale);
        for (int i = 0; i < 4; ++i) {
            char label[32];
            std::snprintf(label, sizeof label, "Wave %d", i + 1);
            ImGui::DragFloat4(label, edit_.wave[size_t(i)].data(), 0.0005f, -100, 100, "%.4f");
            ImGui::SetItemTooltip("kx, ky (wave numbers), height share, speed (rad/s)");
            apply(ctx, r, "wave/" + std::to_string(i), edit_.wave[size_t(i)]);
        }
        ImGui::EndDisabled();
        why_ = blocked;
        ImGui::DragFloat("Current strength", &edit_.flowStrength, 0.05f, -1e3f, 1e3f, "%.2f");
        ImGui::SetItemTooltip("Units per 30 Hz frame; needs a source or sink marker (their ids come from the data)");
        apply(ctx, r, "flowStrength", edit_.flowStrength);
        ImGui::DragFloat("Current radius", &edit_.flowRadius, 5, 0, 1e6f, "%.0f");
        apply(ctx, r, "flowRadius", edit_.flowRadius);
        if (ImGui::Checkbox("Current horizontal only", &edit_.flowLevel)) report(ctx, setWaterField(ctx, r, "flowLevel", edit_.flowLevel));
        if (!blocked.empty()) ImGui::SetItemTooltip("%s", blocked.c_str());
        ImGui::BeginDisabled(!r.overridden);
        if (ImGui::Button("Reset to the data's own")) report(ctx, setWaterField(ctx, r, "", nullptr));
        ImGui::SetItemTooltip("%s", !blocked.empty() ? blocked.c_str() : !r.overridden ? "Not overridden: these are the data's own values." : "Drops the project's override of this volume.");
        ImGui::EndDisabled();
        ImGui::EndDisabled();
        if (!blocked.empty()) ImGui::TextDisabled("%s", blocked.c_str());
        ImGui::TextDisabled("Edits re-enter the unit (the volume is read at load). The drawn water surface is the");
        ImGui::TextDisabled("unit's water mesh: the volume sets swimming, buoyancy, the under-water view and sea waves.");
    }
    static void report(EditorContext& ctx, const std::string& why) {
        if (!why.empty()) ctx.notify.error(why);
    }

    edit::Key key_;
    formats::WaterValues edit_;
    std::string why_; // why the detail fields are disabled now (their tooltip)
};

} // namespace

OU_EDITOR_PANEL(WaterPanel, 2100);

} // namespace ou::editor
