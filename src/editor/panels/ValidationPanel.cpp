// Validation: runs edit::validate over the open project and the loaded units (LevelValidation) and lists the problems;
// clicking one selects its instance.
#include <algorithm>
#include <string>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/LevelValidation.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

class ValidationPanel final : public Panel {
public:
    ValidationPanel() : Panel("Validation", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        ctx.commands.button("tools.validate", ctx, "Validate");
        const auto& v = ctx.validation;
        const size_t errors = size_t(std::ranges::count(v, edit::Issue::Level::Error, &edit::Issue::level));
        ImGui::SameLine(), ImGui::Checkbox(("Errors (" + std::to_string(errors) + ")").c_str(), &showErrors_);
        ImGui::SameLine(), ImGui::Checkbox(("Warnings (" + std::to_string(v.size() - errors) + ")").c_str(), &showWarnings_);
        ImGui::SameLine();
        if (!ctx.validatedFrame) ImGui::TextDisabled("not run yet");
        else ImGui::TextDisabled("as of frame %llu%s", (unsigned long long)ctx.validatedFrame, ctx.project ? "" : " (no project: level checks only)");
        if (ctx.validatedFrame && v.empty()) ImGui::TextColored({0.5f, 0.9f, 0.5f, 1}, "No problems found.");
        if (!v.empty() && ImGui::BeginTable("##issues", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY)) {
            ImGui::TableSetupColumn("Level", ImGuiTableColumnFlags_WidthFixed, 60), ImGui::TableSetupColumn("Check", ImGuiTableColumnFlags_WidthFixed, 130);
            ImGui::TableSetupColumn("Problem"), ImGui::TableSetupScrollFreeze(0, 1), ImGui::TableHeadersRow();
            for (size_t i = 0; i < v.size(); ++i) {
                const edit::Issue& is = v[i];
                const bool error = is.level == edit::Issue::Level::Error;
                if (error ? !showErrors_ : !showWarnings_) continue;
                ImGui::PushID(int(i));
                ImGui::TableNextRow(), ImGui::TableNextColumn();
                const bool selectable = is.key && ctx.instances.find(*is.key);
                const bool selected = selectable && ctx.selection.primary() && *ctx.selection.primary() == *is.key;
                ImGui::BeginDisabled(!selectable);
                if (ImGui::Selectable(error ? "error" : "warning", selected, ImGuiSelectableFlags_SpanAllColumns)) ctx.selection.select(*is.key);
                ImGui::EndDisabled();
                if (selectable) ImGui::SetItemTooltip("Click: select %s/%s", is.key->unit.c_str(), is.key->local().c_str());
                else ImGui::SetItemTooltip("No loaded instance to select for this problem.");
                ImGui::TableNextColumn(), ImGui::TextColored(error ? ImVec4(1, 0.42f, 0.4f, 1) : ImVec4(1, 0.8f, 0.35f, 1), "%s", is.check.c_str());
                ImGui::TableNextColumn(), ImGui::TextWrapped("%s", is.text.c_str());
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::End();
    }

private:
    bool showErrors_ = true, showWarnings_ = true;
};

} // namespace

std::unique_ptr<Panel> makeValidationPanel() { return std::make_unique<ValidationPanel>(); }

} // namespace ou::editor
