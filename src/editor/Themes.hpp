// Editor colour themes (docs/workflow.md): Dark (the default), Light, High Contrast and Slate (an Unreal-like blue
// grey), applied live to Dear ImGui's style and saved in the preferences ("/theme"). Panels colour status text through
// themeColour() instead of fixed values, so it stays readable on every theme.
#pragma once

#include <optional>
#include <span>
#include <string>

#include <imgui.h>

namespace ou::editor {

struct EditorContext;
class CommandRegistry;

enum class Theme : unsigned char { Dark, Light, HighContrast, Slate };
struct ThemeInfo {
    Theme theme;
    const char* id;   // preference value and command suffix ("view.theme-light")
    const char* name; // menu text
};
std::span<const ThemeInfo> themes();
std::optional<Theme> parseTheme(const std::string& id);

// The style's colours (and frame borders) for `t`; remembered as the current theme.
void applyTheme(Theme t);
Theme currentTheme();
// Applies and stores it in the preferences.
void setTheme(EditorContext& ctx, Theme t);

enum class Tone : unsigned char { Error, Warning, Success, Info, Edit, Play, Simulate, Paused };
// A status colour readable on the current theme's panel background.
ImVec4 themeColour(Tone t);

void registerThemeCommands(CommandRegistry& r); // "view.theme-<id>"

} // namespace ou::editor
