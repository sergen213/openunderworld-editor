// Content Browser: the levels to open (chapter starts, loaded units and their portals' targets) and objectlist.txt's types.
#include <set>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"
#include "game/Progress.hpp"

namespace ou::editor {
namespace {

class ContentBrowserPanel final : public Panel {
public:
    ContentBrowserPanel() : Panel("Content Browser", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        ImGui::SetNextItemWidth(260);
        ImGui::InputTextWithHint("##cfilter", "Search", &filter_);
        if (ImGui::BeginTabBar("##content")) {
            if (ImGui::BeginTabItem("Levels")) levels(ctx), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Object types")) types(ctx), ImGui::EndTabItem();
            ImGui::EndTabBar();
        }
        ImGui::End();
    }

private:
    void levels(EditorContext& ctx) {
        ImGui::TextDisabled("Double-click opens the unit (the world reloads there).");
        if (!ImGui::BeginTable("##levels", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) return;
        ImGui::TableSetupColumn("Unit"), ImGui::TableSetupColumn("Source"), ImGui::TableHeadersRow();
        std::set<std::string> listed;
        std::string open; // after the table: openLevel changes the units being listed
        const auto row = [&](const std::string& unit, const std::string& source) {
            if (!listed.insert(unit).second || !matches(unit, filter_)) return;
            ImGui::TableNextRow(), ImGui::TableNextColumn();
            if (ImGui::Selectable(unit.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick) &&
                ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                open = unit;
            ImGui::TableNextColumn(), ImGui::TextDisabled("%s", source.c_str());
        };
        for (size_t c = 0; c < game::kChapters.size(); ++c) row(std::string(game::kChapters[c].unit), "chapter " + std::to_string(c) + " start");
        for (const auto& u : ctx.host->world->units()) {
            row(u.data.name, "loaded");
            for (const auto& p : u.data.portals) row(p.toUnit, "portal from " + u.data.name);
        }
        ImGui::EndTable();
        if (!open.empty()) ctx.openLevel(open);
    }

    void types(const EditorContext& ctx) {
        ImGui::TextDisabled("objectlist.txt: %zu object types (read-only).", ctx.objectList.size());
        if (!ImGui::BeginTable("##types", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) return;
        ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, 60), ImGui::TableSetupColumn("Name"), ImGui::TableHeadersRow();
        for (const auto& [id, name] : ctx.objectList) {
            if (!matches(name, filter_)) continue;
            ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::Text("%u", unsigned(id));
            ImGui::TableNextColumn(), ImGui::TextUnformatted(name.c_str());
        }
        ImGui::EndTable();
    }

    std::string filter_;
};

} // namespace

std::unique_ptr<Panel> makeContentBrowserPanel() { return std::make_unique<ContentBrowserPanel>(); }

} // namespace ou::editor
