#include "editor/CommandRegistry.hpp"

#include <algorithm>
#include <cfloat>
#include <cctype>
#include <sstream>

#include <imgui_stdlib.h>

namespace ou::editor {
namespace {

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

} // namespace

void CommandRegistry::add(Command c) {
    if (auto it = std::ranges::find(commands_, c.id, &Command::id); it != commands_.end()) *it = std::move(c);
    else commands_.push_back(std::move(c));
}

const Command* CommandRegistry::find(const std::string& id) const {
    const auto it = std::ranges::find(commands_, id, &Command::id);
    return it == commands_.end() ? nullptr : &*it;
}

std::string CommandRegistry::blocked(const std::string& id, EditorContext& ctx) const {
    const Command* c = find(id);
    if (!c) return "no command " + id;
    return c->disabled ? c->disabled(ctx) : "";
}

std::string CommandRegistry::execute(const std::string& id, EditorContext& ctx) {
    std::string why = blocked(id, ctx);
    if (why.empty()) find(id)->run(ctx); // run may add commands: no reference held across it
    return why;
}

std::string CommandRegistry::chordName(ImGuiKeyChord chord) {
    const ImGuiKey key = ImGuiKey(chord & ~ImGuiMod_Mask_);
    if (key == ImGuiKey_None) return "";
    std::string s;
    if (chord & ImGuiMod_Ctrl) s += "Ctrl+";
    if (chord & ImGuiMod_Shift) s += "Shift+";
    if (chord & ImGuiMod_Alt) s += "Alt+";
    if (chord & ImGuiMod_Super) s += "Super+";
    return s + ImGui::GetKeyName(key);
}

bool CommandRegistry::matches(const Command& c, const std::string& filter) {
    const std::string hay = lower(c.category + ": " + c.label);
    std::istringstream words(lower(filter));
    for (std::string w; words >> w;)
        if (hay.find(w) == std::string::npos) return false;
    return true;
}

void CommandRegistry::menuItem(const std::string& id, EditorContext& ctx) {
    const Command* c = find(id);
    if (!c) return;
    const std::string why = blocked(id, ctx), keys = chordName(c->shortcut);
    const std::string label = labelNow(*c, ctx) + "##" + id;
    if (ImGui::MenuItem(label.c_str(), keys.empty() ? nullptr : keys.c_str(), c->checked && c->checked(ctx), why.empty()))
        execute(id, ctx);
    if (!why.empty()) ImGui::SetItemTooltip("%s", why.c_str());
    else if (!c->tooltip.empty()) ImGui::SetItemTooltip("%s", c->tooltip.c_str());
}

void CommandRegistry::button(const std::string& id, EditorContext& ctx, const char* label) {
    const Command* c = find(id);
    if (!c) return;
    const std::string why = blocked(id, ctx), keys = chordName(c->shortcut);
    ImGui::BeginDisabled(!why.empty());
    const bool on = c->checked && c->checked(ctx); // a toggle that is on shows pressed
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    const bool pressed = ImGui::Button(label ? label : c->label.c_str());
    if (on) ImGui::PopStyleColor();
    ImGui::EndDisabled();
    const std::string tip = !why.empty() ? why : (c->labelOf ? c->labelOf(ctx) + "\n" : "") + c->tooltip + (keys.empty() ? "" : " (" + keys + ")");
    if (!tip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", tip.c_str());
    if (pressed) execute(id, ctx);
}

void CommandRegistry::shortcuts(EditorContext& ctx) {
    std::vector<std::string> due; // collected first: a command's run may change the registry
    for (const Command& c : commands_)
        if ((c.shortcut != ImGuiKey_None && ImGui::IsKeyChordPressed(c.shortcut)) || (c.shortcut2 != ImGuiKey_None && ImGui::IsKeyChordPressed(c.shortcut2)))
            due.push_back(c.id);
    for (const auto& id : due) execute(id, ctx);
}

void CommandRegistry::drawPalette(EditorContext& ctx) {
    if (!paletteOpen_) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.12f}, ImGuiCond_Always, {0.5f, 0});
    ImGui::SetNextWindowSize({std::min(560.0f, vp->Size.x * 0.8f), 0});
    if (paletteFocus_) ImGui::SetNextWindowFocus();
    ImGui::Begin("Command Palette", &paletteOpen_,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool enter = ImGui::InputTextWithHint("##palette", "Type a command", &paletteFilter_, ImGuiInputTextFlags_EnterReturnsTrue);
    if (ImGui::IsItemEdited()) paletteIndex_ = 0;
    std::vector<const Command*> shown;
    for (const Command& c : commands_)
        if (matches(c, paletteFilter_)) shown.push_back(&c);
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) paletteIndex_ = std::min(paletteIndex_ + 1, int(shown.size()) - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) paletteIndex_ = std::max(paletteIndex_ - 1, 0);
    std::string run;
    if (enter && paletteIndex_ < int(shown.size())) run = shown[size_t(paletteIndex_)]->id;
    if (ImGui::BeginChild("##commands", {0, std::min(12.0f, float(std::max<size_t>(shown.size(), 1))) * ImGui::GetTextLineHeightWithSpacing()})) {
        for (int i = 0; i < int(shown.size()); ++i) {
            const Command& c = *shown[size_t(i)];
            const std::string why = blocked(c.id, ctx), keys = chordName(c.shortcut);
            const std::string label = c.category + ": " + labelNow(c, ctx) + "##" + c.id;
            ImGui::BeginDisabled(!why.empty());
            if (ImGui::Selectable(label.c_str(), i == paletteIndex_)) run = c.id;
            ImGui::EndDisabled();
            if (!why.empty()) ImGui::SetItemTooltip("%s", why.c_str());
            if (i == paletteIndex_) ImGui::SetScrollHereY();
            if (!keys.empty()) // right-aligned in the row
                ImGui::GetWindowDrawList()->AddText({ImGui::GetItemRectMax().x - ImGui::CalcTextSize(keys.c_str()).x - ImGui::GetStyle().ScrollbarSize, ImGui::GetItemRectMin().y},
                                                    ImGui::GetColorU32(ImGuiCol_TextDisabled), keys.c_str());
        }
        if (shown.empty()) ImGui::TextDisabled("No command matches.");
    }
    ImGui::EndChild();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) || (!paletteFocus_ && !ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))) paletteOpen_ = false;
    paletteFocus_ = false;
    ImGui::End();
    if (!run.empty()) {
        paletteOpen_ = false;
        execute(run, ctx);
    }
}

std::string commandsMarkdown(const CommandRegistry& r) {
    const auto cell = [](const std::string& s) { // one table cell: pipes and angle brackets escaped, line breaks as spaces
        std::string out;
        for (const char c : s)
            out += c == '|' ? "\\|" : c == '\n' ? " " : c == '<' ? "&lt;" : c == '>' ? "&gt;" : std::string(1, c);
        return out;
    };
    std::vector<std::string> categories;
    for (const auto& c : r.all())
        if (std::ranges::find(categories, c.category) == categories.end()) categories.push_back(c.category);
    std::string md = "# Keyboard shortcuts and commands\n\n"
                     "Generated by `ou-editor --list-commands` from the editor's command registry: menus, the toolbar, the "
                     "command palette (Ctrl+Shift+P) and the shortcuts below all run these commands. `ctest -R "
                     "editor_shortcuts_doc` checks this file matches.\n";
    for (const auto& cat : categories) {
        md += "\n## " + cat + "\n\n| Command | Shortcut | Id | What it does |\n|---|---|---|---|\n";
        for (const auto& c : r.all()) {
            if (c.category != cat) continue;
            std::string keys = CommandRegistry::chordName(c.shortcut);
            if (const std::string second = CommandRegistry::chordName(c.shortcut2); !second.empty()) keys += ", " + second;
            md += "| " + cell(c.label) + " | " + (keys.empty() ? "" : "`" + keys + "`") + " | `" + c.id + "` | " + cell(c.tooltip) + " |\n";
        }
    }
    return md;
}

} // namespace ou::editor
