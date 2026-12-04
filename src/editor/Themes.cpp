// Colour themes (Themes.hpp).
#include "editor/Themes.hpp"

#include "editor/CommandRegistry.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

constexpr ThemeInfo kThemes[] = {
    {Theme::Dark, "dark", "Dark"},
    {Theme::Light, "light", "Light"},
    {Theme::HighContrast, "high-contrast", "High Contrast"},
    {Theme::Slate, "slate", "Slate"},
};
Theme current = Theme::Dark;

struct Palette {
    ImVec4 bg, panel, popup, frame, hover, header, accent, accentHi, border, text, textDisabled;
};

Palette palette(Theme t) {
    switch (t) {
    case Theme::Light:
        return {{0.80f, 0.80f, 0.82f, 1}, {0.93f, 0.93f, 0.94f, 1}, {0.97f, 0.97f, 0.98f, 0.98f}, {0.99f, 0.99f, 1.00f, 1},
                {0.84f, 0.87f, 0.93f, 1}, {0.86f, 0.86f, 0.88f, 1}, {0.16f, 0.45f, 0.82f, 1}, {0.10f, 0.36f, 0.72f, 1},
                {0.62f, 0.62f, 0.66f, 1}, {0.06f, 0.06f, 0.07f, 1}, {0.45f, 0.45f, 0.48f, 1}};
    case Theme::HighContrast:
        return {{0, 0, 0, 1}, {0, 0, 0, 1}, {0.03f, 0.03f, 0.03f, 1}, {0.10f, 0.10f, 0.10f, 1},
                {0.25f, 0.25f, 0.05f, 1}, {0.16f, 0.16f, 0.16f, 1}, {1.00f, 0.85f, 0.00f, 1}, {1.00f, 1.00f, 0.30f, 1},
                {1, 1, 1, 1}, {1, 1, 1, 1}, {0.72f, 0.72f, 0.72f, 1}};
    case Theme::Slate:
        return {{0.06f, 0.06f, 0.07f, 1}, {0.14f, 0.14f, 0.15f, 1}, {0.10f, 0.10f, 0.11f, 0.98f}, {0.06f, 0.06f, 0.07f, 1},
                {0.22f, 0.23f, 0.26f, 1}, {0.19f, 0.20f, 0.22f, 1}, {0.00f, 0.44f, 0.88f, 1}, {0.05f, 0.56f, 1.00f, 1},
                {0.03f, 0.03f, 0.03f, 1}, {0.86f, 0.87f, 0.89f, 1}, {0.46f, 0.47f, 0.50f, 1}};
    case Theme::Dark:
        break;
    }
    return {{0.09f, 0.09f, 0.10f, 1}, {0.13f, 0.13f, 0.14f, 1}, {0.11f, 0.11f, 0.12f, 0.98f}, {0.18f, 0.18f, 0.19f, 1},
            {0.26f, 0.26f, 0.28f, 1}, {0.20f, 0.20f, 0.22f, 1}, {0.16f, 0.45f, 0.82f, 1}, {0.24f, 0.55f, 0.92f, 1},
            {0.05f, 0.05f, 0.05f, 1}, {1, 1, 1, 1}, {0.50f, 0.50f, 0.50f, 1}};
}

} // namespace

std::span<const ThemeInfo> themes() { return kThemes; }

std::optional<Theme> parseTheme(const std::string& id) {
    for (const auto& t : kThemes)
        if (id == t.id) return t.theme;
    return std::nullopt;
}

void applyTheme(Theme t) {
    current = t;
    ImGuiStyle& s = ImGui::GetStyle();
    if (t == Theme::Light) ImGui::StyleColorsLight(&s);
    else ImGui::StyleColorsDark(&s);
    s.FrameBorderSize = t == Theme::HighContrast || t == Theme::Light ? 1.0f : 0.0f; // fields stand out from the panel
    const Palette p = palette(t);
    ImVec4* c = s.Colors; // neutral greys of an engine editor and one accent
    const ImVec4 a = p.accent;
    c[ImGuiCol_Text] = p.text, c[ImGuiCol_TextDisabled] = p.textDisabled;
    c[ImGuiCol_WindowBg] = p.panel, c[ImGuiCol_ChildBg] = p.panel, c[ImGuiCol_PopupBg] = p.popup;
    c[ImGuiCol_MenuBarBg] = p.bg, c[ImGuiCol_TitleBg] = p.bg, c[ImGuiCol_TitleBgActive] = p.bg, c[ImGuiCol_TitleBgCollapsed] = p.bg;
    c[ImGuiCol_Border] = p.border;
    c[ImGuiCol_FrameBg] = p.frame, c[ImGuiCol_FrameBgHovered] = p.hover, c[ImGuiCol_FrameBgActive] = p.hover;
    c[ImGuiCol_Button] = t == Theme::Light ? p.header : p.frame, c[ImGuiCol_ButtonHovered] = p.hover, c[ImGuiCol_ButtonActive] = a;
    c[ImGuiCol_Header] = p.header, c[ImGuiCol_HeaderHovered] = p.hover, c[ImGuiCol_HeaderActive] = a;
    c[ImGuiCol_Tab] = p.bg, c[ImGuiCol_TabHovered] = p.hover, c[ImGuiCol_TabSelected] = p.panel, c[ImGuiCol_TabSelectedOverline] = a;
    c[ImGuiCol_TabDimmed] = p.bg, c[ImGuiCol_TabDimmedSelected] = p.panel;
    c[ImGuiCol_CheckMark] = p.accentHi, c[ImGuiCol_SliderGrab] = a, c[ImGuiCol_SliderGrabActive] = p.accentHi;
    c[ImGuiCol_DockingPreview] = {a.x, a.y, a.z, 0.5f}, c[ImGuiCol_DockingEmptyBg] = {0, 0, 0, 0};
    c[ImGuiCol_SeparatorHovered] = a, c[ImGuiCol_SeparatorActive] = p.accentHi, c[ImGuiCol_ResizeGripHovered] = a;
    c[ImGuiCol_TextSelectedBg] = {a.x, a.y, a.z, 0.45f}, c[ImGuiCol_NavCursor] = p.accentHi;
    if (t == Theme::HighContrast) { // white text stays readable on pressed buttons, toggles and selected rows: dark gold, not the yellow
        const ImVec4 gold{0.50f, 0.40f, 0.00f, 1};
        c[ImGuiCol_ButtonActive] = gold, c[ImGuiCol_HeaderActive] = gold, c[ImGuiCol_Header] = {0.30f, 0.30f, 0.30f, 1};
        c[ImGuiCol_TabSelected] = {0.22f, 0.22f, 0.22f, 1}, c[ImGuiCol_Separator] = p.border;
    }
}

Theme currentTheme() { return current; }

void setTheme(EditorContext& ctx, Theme t) {
    applyTheme(t);
    ctx.prefs.set("/theme", kThemes[size_t(t)].id);
}

ImVec4 themeColour(Tone t) {
    const bool light = current == Theme::Light;
    switch (t) {
    case Tone::Error: return light ? ImVec4(0.72f, 0.08f, 0.06f, 1) : ImVec4(1, 0.42f, 0.4f, 1);
    case Tone::Warning: return light ? ImVec4(0.58f, 0.36f, 0.0f, 1) : ImVec4(1, 0.8f, 0.35f, 1);
    case Tone::Success: return light ? ImVec4(0.08f, 0.48f, 0.12f, 1) : ImVec4(0.5f, 0.92f, 0.5f, 1);
    case Tone::Info: return light ? ImVec4(0.08f, 0.30f, 0.70f, 1) : ImVec4(0.55f, 0.75f, 1, 1);
    case Tone::Edit: return ImGui::GetStyleColorVec4(ImGuiCol_Text);
    case Tone::Play: return light ? ImVec4(0.05f, 0.50f, 0.08f, 1) : ImVec4(0.35f, 0.85f, 0.35f, 1);
    case Tone::Simulate: return light ? ImVec4(0.05f, 0.30f, 0.75f, 1) : ImVec4(0.35f, 0.65f, 1.0f, 1);
    case Tone::Paused: return light ? ImVec4(0.62f, 0.38f, 0.0f, 1) : ImVec4(0.95f, 0.7f, 0.2f, 1);
    }
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
}

void registerThemeCommands(CommandRegistry& r) {
    for (const auto& t : kThemes)
        r.add({std::string("view.theme-") + t.id, std::string(t.name) + " Theme", "Window", ImGuiKey_None,
               std::string("The editor's colours: ") + t.name + " (applied at once, kept in the preferences).", {},
               [th = t.theme](EditorContext& c) { setTheme(c, th); }, [th = t.theme](EditorContext&) { return currentTheme() == th; }});
}

} // namespace ou::editor
