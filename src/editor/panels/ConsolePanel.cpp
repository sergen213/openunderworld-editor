// Console: a command line over the Console interpreter (editor command ids and built-ins), with history (Up / Down)
// and completion (Tab).
#include <algorithm>
#include <string>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

class ConsolePanel final : public Panel {
public:
    ConsolePanel() : Panel("Console", Slot::Bottom) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        const float inputHeight = ImGui::GetFrameHeightWithSpacing();
        if (ImGui::BeginChild("##out", {0, -inputHeight}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
            const auto& lines = ctx.console.lines();
            ImGuiListClipper clip;
            clip.Begin(int(lines.size()));
            while (clip.Step())
                for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                    const Console::Line& l = lines[size_t(i)];
                    const ImVec4 c = l.kind == Console::Line::Kind::Error   ? ImVec4(1, 0.42f, 0.4f, 1)
                                     : l.kind == Console::Line::Kind::Input ? ImVec4(0.55f, 0.75f, 1, 1)
                                                                            : ImVec4(0.85f, 0.85f, 0.85f, 1);
                    ImGui::TextColored(c, "%s", l.text.c_str());
                }
            if (lines.size() != shown_) ImGui::SetScrollHereY(1), shown_ = lines.size();
        }
        ImGui::EndChild();
        ImGui::SetNextItemWidth(-1);
        self_ = this, ctx_ = &ctx;
        const ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCompletion;
        if (ImGui::InputTextWithHint("##line", "command id or built-in (help); Tab completes, Up / Down history", &line_, flags, callback)) {
            ctx.console.execute(ctx, line_);
            line_.clear(), historyPos_ = -1;
            ImGui::SetKeyboardFocusHere(-1);
        }
        ImGui::End();
    }

private:
    std::string line_;
    int historyPos_ = -1; // -1: the line being typed
    size_t shown_ = 0;
    EditorContext* ctx_ = nullptr;
    static inline ConsolePanel* self_ = nullptr;

    static int callback(ImGuiInputTextCallbackData* d) {
        ConsolePanel& p = *self_;
        Console& con = p.ctx_->console;
        const auto set = [&](const std::string& s) { d->DeleteChars(0, d->BufTextLen), d->InsertChars(0, s.c_str()); };
        if (d->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
            const int n = int(con.history().size());
            if (!n) return 0;
            if (d->EventKey == ImGuiKey_UpArrow) p.historyPos_ = p.historyPos_ < 0 ? n - 1 : std::max(0, p.historyPos_ - 1);
            else if (d->EventKey == ImGuiKey_DownArrow && p.historyPos_ >= 0) p.historyPos_ = p.historyPos_ + 1 >= n ? -1 : p.historyPos_ + 1;
            set(p.historyPos_ < 0 ? std::string() : con.history()[size_t(p.historyPos_)]);
        } else if (d->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
            const std::string text(d->Buf, size_t(d->BufTextLen));
            const auto options = con.complete(*p.ctx_, text);
            if (options.empty()) return 0;
            std::string common = options[0]; // the longest shared prefix of the options
            for (const auto& o : options) common.resize(std::min(common.size(), size_t(std::mismatch(common.begin(), common.end(), o.begin(), o.end()).first - common.begin())));
            const size_t wordStart = text.find_last_of(' ') == std::string::npos ? 0 : text.find_last_of(' ') + 1;
            set(text.substr(0, wordStart) + common + (options.size() == 1 ? " " : ""));
            if (options.size() > 1) { // list them in the output
                std::string all;
                for (const auto& o : options) all += o + "  ";
                con.print(all);
            }
        }
        return 0;
    }
};

} // namespace

std::unique_ptr<Panel> makeConsolePanel() { return std::make_unique<ConsolePanel>(); }

} // namespace ou::editor
