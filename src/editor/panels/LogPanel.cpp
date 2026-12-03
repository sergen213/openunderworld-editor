// Log: the process's stderr lines (LogCapture), coloured by severity, with a filter, severity toggles, copy and clear.
#include <algorithm>
#include <set>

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
        if (ctx.logFocus) show_ = {}, show_[size_t(*ctx.logFocus)] = true, ctx.logFocus.reset();
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        ImGui::SetNextItemWidth(260);
        ImGui::InputTextWithHint("##lfilter", "Filter", &filter_);
        static constexpr const char* kSev[] = {"Info", "Warnings", "Errors"};
        std::array<size_t, 3> count{};
        for (const auto& l : lines_) ++count[size_t(l.severity)];
        for (int i = 0; i < 3; ++i)
            ImGui::SameLine(), ImGui::Checkbox((std::string(kSev[i]) + " (" + std::to_string(count[size_t(i)]) + ")###sev" + std::to_string(i)).c_str(), &show_[size_t(i)]);
        // Source: the line's prefix up to its first ':' ("ou-game", "ou-editor", "[imgui-error] In window ..." -> "[imgui-error]")
        ImGui::SameLine(), ImGui::SetNextItemWidth(140);
        if (ImGui::BeginCombo("##source", source_.empty() ? "All sources" : source_.c_str())) {
            if (ImGui::Selectable("All sources", source_.empty())) source_.clear();
            std::set<std::string> seen;
            for (const auto& l : lines_) seen.insert(sourceOf(l.text));
            for (const auto& s : seen)
                if (!s.empty() && ImGui::Selectable(s.c_str(), s == source_)) source_ = s;
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("Only lines from one source (the text before the line's first ':' or space).");
        ImGui::SameLine();
        std::vector<const LogLine*> shown;
        for (const auto& l : lines_)
            if (show_[size_t(l.severity)] && matches(l.text, filter_) && (source_.empty() || sourceOf(l.text) == source_)) shown.push_back(&l);
        if (ImGui::Button("Copy")) {
            std::string all;
            for (const LogLine* l : shown) all += l->text + "\n";
            ImGui::SetClipboardText(all.c_str());
        }
        ImGui::SetItemTooltip("Copies the lines shown (filter applied) to the clipboard.");
        ImGui::SameLine();
        if (ImGui::Button("Clear")) {
            lines_.clear(), shown.clear();
            if (ctx.log) ctx.log->resetCounts();
        }
        ImGui::SetItemTooltip("Empties the panel and resets the status bar's error / warning counters.");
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
    std::string filter_, source_;
    static std::string sourceOf(const std::string& line) { return line.substr(0, std::min(line.find(':'), line.find(' '))); }
    std::array<bool, 3> show_{true, true, true};
    bool autoScroll_ = true;
};

} // namespace

std::unique_ptr<Panel> makeLogPanel() { return std::make_unique<LogPanel>(); }

} // namespace ou::editor
