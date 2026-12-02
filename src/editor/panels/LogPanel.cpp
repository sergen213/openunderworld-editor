// Log: the process's stderr lines (LogCapture), coloured by severity, with a filter, severity toggles, copy and clear.
#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {
namespace {

class LogPanel final : public Panel {
public:
    LogPanel() : Panel("Log", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        fetched_ = ctx.log ? ctx.log->fetch(fetched_, lines_) : 0; // what arrived while hidden too (LogCapture keeps kKeep)
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        ImGui::SetNextItemWidth(260);
        ImGui::InputTextWithHint("##lfilter", "Filter", &filter_);
        static constexpr const char* kSev[] = {"Info", "Warnings", "Errors"};
        for (int i = 0; i < 3; ++i) ImGui::SameLine(), ImGui::Checkbox(kSev[i], &show_[size_t(i)]);
        ImGui::SameLine();
        std::vector<const LogLine*> shown;
        for (const auto& l : lines_)
            if (show_[size_t(l.severity)] && matches(l.text, filter_)) shown.push_back(&l);
        if (ImGui::Button("Copy")) {
            std::string all;
            for (const LogLine* l : shown) all += l->text + "\n";
            ImGui::SetClipboardText(all.c_str());
        }
        ImGui::SetItemTooltip("Copies the lines shown (filter applied) to the clipboard.");
        ImGui::SameLine();
        if (ImGui::Button("Clear")) lines_.clear(), shown.clear();
        ImGui::SameLine();
        ImGui::Checkbox("Auto-scroll", &autoScroll_);
        if (!ctx.log) ImGui::TextDisabled("stderr could not be captured: the log goes to the terminal only.");
        if (ImGui::BeginChild("##lines", {0, 0}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGuiListClipper clip;
            clip.Begin(int(shown.size()));
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                    const LogLine& l = *shown[size_t(i)];
                    const ImVec4 c = l.severity == Severity::Error     ? ImVec4(1, 0.42f, 0.4f, 1)
                                     : l.severity == Severity::Warning ? ImVec4(1, 0.8f, 0.35f, 1)
                                                                       : ImVec4(0.85f, 0.85f, 0.85f, 1);
                    ImGui::TextColored(c, "%s", l.text.c_str());
                }
            if (autoScroll_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20) ImGui::SetScrollHereY(1);
        }
        ImGui::EndChild();
        ImGui::End();
    }

private:
    std::vector<LogLine> lines_;
    size_t fetched_ = 0;
    std::string filter_;
    std::array<bool, 3> show_{true, true, true};
    bool autoScroll_ = true;
};

} // namespace

std::unique_ptr<Panel> makeLogPanel() { return std::make_unique<LogPanel>(); }

} // namespace ou::editor
