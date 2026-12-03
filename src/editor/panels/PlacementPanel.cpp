// Placement palette (docs/level-tools.md): the object types the game's units place (edit::PlacementCatalog), searched and
// filtered by category; a row is dragged onto the viewport, armed for click placement or placed at the camera pivot.
// Each type shows where it is used, its default flags, its script links and how it can be placed in the current unit.
#include <cstring>
#include <set>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/LevelTools.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

class PlacementPanel final : public Panel {
public:
    PlacementPanel() : Panel("Placement", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        if (!ctx.host || !ctx.host->world) {
            ImGui::TextDisabled("No world.");
            return ImGui::End();
        }
        auto& L = level(ctx);
        L.palette.poll();
        if (!L.palette.ready())
            ImGui::ProgressBar(L.palette.unitsTotal() ? float(L.palette.unitsDone()) / float(L.palette.unitsTotal()) : 0, {-1, 0},
                               ("Scanning units " + std::to_string(L.palette.unitsDone()) + " / " + std::to_string(L.palette.unitsTotal())).c_str());
        const std::string unit = ctx.host->world->currentUnit().data.name;
        ImGui::SetNextItemWidth(-160);
        ImGui::InputTextWithHint("##search", "Search types", search_, sizeof search_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
        std::set<edit::Category> present;
        for (const auto& t : L.palette.types()) present.insert(t.category);
        if (ImGui::BeginCombo("##category", category_ ? edit::categoryName(*category_) : "All categories")) {
            if (ImGui::Selectable("All categories", !category_)) category_.reset();
            for (const auto c : present)
                if (ImGui::Selectable(edit::categoryName(c), category_ == c)) category_ = c;
            ImGui::EndCombo();
        }
        ImGui::Checkbox("Placeable here only", &hereOnly_);
        ImGui::SameLine();
        ImGui::TextDisabled("unit %s", unit.c_str());

        const float listHeight = ImGui::GetContentRegionAvail().y * 0.55f;
        if (ImGui::BeginTable("types", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable,
                              {0, listHeight})) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Type"), ImGui::TableSetupColumn("Category"), ImGui::TableSetupColumn("Units");
            ImGui::TableSetupColumn("Here"), ImGui::TableSetupColumn("Place");
            ImGui::TableHeadersRow();
            for (const auto& t : L.palette.types()) {
                if (category_ && t.category != *category_) continue;
                if (!matches(t.name, search_)) continue;
                const auto how = edit::placeHow(t, unit);
                if (hereOnly_ && how.mode == edit::PlaceHow::Mode::None) continue;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(t.objectId);
                if (ImGui::Selectable(t.name.c_str(), selected_ == t.objectId, ImGuiSelectableFlags_SpanAllColumns)) selected_ = t.objectId;
                if (how.mode != edit::PlaceHow::Mode::None && ImGui::BeginDragDropSource()) { // dropped on the viewport: placed there
                    ImGui::SetDragDropPayload("OU_PLACE_TYPE", &t.objectId, sizeof t.objectId);
                    ImGui::Text("Place %s", t.name.c_str());
                    ImGui::EndDragDropSource();
                }
                if (ImGui::IsItemHovered() && how.mode == edit::PlaceHow::Mode::None) ImGui::SetTooltip("%s", how.note.c_str());
                ImGui::PopID();
                ImGui::TableNextColumn(), ImGui::TextUnformatted(edit::categoryName(t.category));
                ImGui::TableNextColumn(), ImGui::Text("%zu", t.units.size());
                ImGui::TableNextColumn(), ImGui::Text("%u", t.units.contains(unit) ? t.units.at(unit) : 0u);
                ImGui::TableNextColumn(),
                    ImGui::TextUnformatted(how.mode == edit::PlaceHow::Mode::Copy ? "copy" : how.mode == edit::PlaceHow::Mode::Blank ? "new" : "-");
            }
            ImGui::EndTable();
        }
        details(ctx, L, unit);
        ImGui::End();
    }

private:
    void details(EditorContext& ctx, LevelServices& L, const std::string& unit) {
        const edit::PlaceType* t = selected_ ? L.palette.find(*selected_) : nullptr;
        if (!t) {
            ImGui::TextDisabled("Select a type. Drag it onto the viewport to place it on the surface there.");
            notPlaceable();
            return;
        }
        const auto how = edit::placeHow(*t, unit);
        ImGui::SeparatorText(t->name.c_str());
        if (ImGui::BeginTable("props", 2, ImGuiTableFlags_SizingStretchProp)) {
            textRow("Object id", "%u", unsigned(t->objectId));
            textRow("Category", "%s", edit::categoryName(t->category));
            textRow("Runtime", "%s", t->runtime.empty() ? "no script object" : t->runtime.c_str());
            textRow("Intros", "%u in %zu units (%u with intro data, %u with a script)", t->total, t->units.size(), t->withData, t->withScript);
            textRow("Default flags", "%02X %02X %02X %02X", t->flags[0], t->flags[1], t->flags[2], t->flags[3]);
            textRow("Script links", "%u instances named by one intro script%s", t->links, t->links ? " (copies drive the same ones)" : "");
            ImGui::EndTable();
        }
        ImGui::TextWrapped("%s: %s", how.mode == edit::PlaceHow::Mode::None ? "Cannot be placed here" : "Placing", how.note.c_str());
        const std::string blocked = how.mode == edit::PlaceHow::Mode::None ? how.note : ctx.editBlocked();
        ImGui::BeginDisabled(!blocked.empty());
        if (ImGui::Button("Place at camera pivot"))
            if (const std::string why = placeObject(ctx, t->objectId, ctx.camera.pivot()); !why.empty()) ctx.notify.warn(why);
        ImGui::SameLine();
        if (ImGui::Button(L.armed == t->objectId ? "Placing... (click the viewport)" : "Click to place")) L.armed = t->objectId;
        ImGui::EndDisabled();
        if (!blocked.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", blocked.c_str());
        if (ImGui::TreeNode("Units using it")) {
            for (const auto& [u, c] : t->units) ImGui::Text("%s  %u", u.c_str(), c);
            ImGui::TreePop();
        }
        notPlaceable();
    }

    static void notPlaceable() {
        if (!ImGui::TreeNode("Listed for inspection only")) return;
        ImGui::TextWrapped("Unit lights: the unit's light table is edited in place (Lighting panel); the override model has no record that adds one.");
        ImGui::TextWrapped("Ledges, ladders, poles, ropes and other traversal markup: collision markup of the unit's terrain; the override model "
                           "has no markup records (swing poles and grapple anchors that are objects are in the list).");
        ImGui::TextWrapped("Portals and streaming: unit data the editor shows, not records it can add.");
        ImGui::TreePop();
    }

    char search_[128] = "";
    std::optional<edit::Category> category_;
    std::optional<uint16_t> selected_;
    bool hereOnly_ = false;
};

} // namespace

std::unique_ptr<Panel> makePlacementPanel() { return std::make_unique<PlacementPanel>(); }

} // namespace ou::editor
