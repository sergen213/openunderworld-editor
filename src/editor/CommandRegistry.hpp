// Every user action of the editor is one registered Command (docs/ARCHITECTURE.md §5): menus, the toolbar, keyboard
// shortcuts and the command palette (Ctrl+Shift+P) all execute it through here, so each action has one implementation
// and one enabled rule.
#pragma once

#include <functional>
#include <string>
#include <vector>

#include <imgui.h> // ImGuiKeyChord

namespace ou::editor {

struct EditorContext;

struct Command {
    std::string id;       // "play.simulate": stable (scenarios and preferences name it)
    std::string label;    // menu / palette text
    std::string category; // palette grouping ("Play", "Edit", "Window", ...)
    ImGuiKeyChord shortcut = ImGuiKey_None;
    std::string tooltip;
    // Why it cannot run now ("" = it can). Null = always enabled.
    std::function<std::string(EditorContext&)> disabled;
    std::function<void(EditorContext&)> run;
    std::function<bool(EditorContext&)> checked; // a toggle's state (menus show a check mark); null = not a toggle
    ImGuiKeyChord shortcut2 = ImGuiKey_None;     // a second chord (Redo: Ctrl+Y and Ctrl+Shift+Z)
    std::function<std::string(EditorContext&)> labelOf; // the label now ("Undo Move intro:12"); null = `label`
};

class CommandRegistry {
public:
    void add(Command c); // replaces one with the same id
    const Command* find(const std::string& id) const;
    const std::vector<Command>& all() const { return commands_; }

    // "" = runnable, else why not ("no command <id>" for an unknown id).
    std::string blocked(const std::string& id, EditorContext& ctx) const;
    // Runs it when enabled; returns blocked()'s answer.
    std::string execute(const std::string& id, EditorContext& ctx);

    // ---- Dear ImGui front ends (inside a frame) ----
    // A menu item for the command (label, shortcut text, check mark, greyed out with the reason as tooltip).
    void menuItem(const std::string& id, EditorContext& ctx);
    // A toolbar button; `label` overrides the command's.
    void button(const std::string& id, EditorContext& ctx, const char* label = nullptr);
    // Runs the commands whose shortcut was pressed this frame. The caller decides whether shortcuts apply at all.
    void shortcuts(EditorContext& ctx);
    // The palette: open() shows it; draw() every frame (a filter field, the matching commands, Enter / click runs).
    void openPalette() { paletteOpen_ = paletteFocus_ = true, paletteFilter_.clear(), paletteIndex_ = 0; }
    void drawPalette(EditorContext& ctx);
    bool paletteOpen() const { return paletteOpen_; }

    static std::string chordName(ImGuiKeyChord chord); // "Ctrl+Shift+P"; "" for none
    static std::string labelNow(const Command& c, EditorContext& ctx) { return c.labelOf ? c.labelOf(ctx) : c.label; }
    // The palette's match: every space-separated word of `filter` in "category: label" (case-insensitive).
    static bool matches(const Command& c, const std::string& filter);

private:
    std::vector<Command> commands_;
    bool paletteOpen_ = false, paletteFocus_ = false;
    std::string paletteFilter_;
    int paletteIndex_ = 0;
};

// The keyboard shortcut reference (docs/shortcuts.md, `ou-editor --list-commands`): one table per category in
// registration order, each command's label, shortcut(s), id and tooltip.
std::string commandsMarkdown(const CommandRegistry& r);

} // namespace ou::editor
