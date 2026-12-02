// History: the project's transactions, oldest first; the current state is the last applied one. Clicking a row undoes or
// redoes up to it (each step through edit::Commands, so the world follows).
#include <imgui.h>

#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

class HistoryPanel final : public Panel {
public:
    HistoryPanel() : Panel("History", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        if (!ctx.project) {
            ImGui::TextDisabled("No project open: edits need one (File > New Project / Open Project).");
            return ImGui::End();
        }
        const edit::History& h = ctx.history;
        const std::string blocked = ctx.editBlocked();
        ImGui::Text("%zu transaction(s), at %zu%s", h.size(), h.position(), ctx.dirty() ? " | unsaved" : " | saved");
        std::optional<size_t> jump; // target position: transactions [0, jump) applied
        if (ImGui::BeginChild("##history", {0, 0}, ImGuiChildFlags_Borders)) {
            ImGui::BeginDisabled(!blocked.empty());
            if (ImGui::Selectable("(project opened)", h.position() == 0)) jump = 0;
            for (size_t i = 0; i < h.size(); ++i) {
                ImGui::PushID(int(i));
                const bool undone = i >= h.position();
                if (undone) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                if (ImGui::Selectable(h.at(i).label.c_str(), i + 1 == h.position())) jump = i + 1;
                if (undone) ImGui::PopStyleColor();
                ImGui::PopID();
            }
            ImGui::EndDisabled();
            if (!blocked.empty() && ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ChildWindows))
                ImGui::SetTooltip("%s", blocked.c_str());
        }
        ImGui::EndChild();
        ImGui::End();
        if (jump && ctx.edits) {
            while (h.position() > *jump && ctx.edits->undo()) {}
            while (h.position() < *jump && ctx.edits->redo()) {}
        }
    }
};

} // namespace

std::unique_ptr<Panel> makeHistoryPanel() { return std::make_unique<HistoryPanel>(); }

} // namespace ou::editor
