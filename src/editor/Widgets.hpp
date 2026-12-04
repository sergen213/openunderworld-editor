// Small Dear ImGui helpers the panels share.
#pragma once

#include <algorithm>
#include <cctype>
#include <string>

#include <glm/glm.hpp>
#include <imgui.h>

#include "editor/Themes.hpp"

namespace ou::editor {

// Case-insensitive substring filter; an empty filter matches everything.
inline bool matches(const std::string& text, const std::string& filter) {
    if (filter.empty()) return true;
    const auto lower = [](std::string s) {
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    };
    return lower(text).find(lower(filter)) != std::string::npos;
}

// Two-column property table rows.
inline void vec3Row(const char* label, glm::vec3 v) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn(), ImGui::TextUnformatted(label);
    ImGui::TableNextColumn(), ImGui::Text("%.1f  %.1f  %.1f", v.x, v.y, v.z);
}
template <class... A> void textRow(const char* label, const char* fmt, A... a) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn(), ImGui::TextUnformatted(label);
    ImGui::TableNextColumn(), ImGui::Text(fmt, a...);
}

// The session's colour (viewport border, status bar): text colour Edit (the authored level), green Play / blue Simulate
// (the runtime, discarded at Stop), amber while paused; shades readable on the current theme.
inline ImVec4 modeColour(bool editing, bool play, bool paused) {
    return themeColour(editing ? Tone::Edit : paused ? Tone::Paused : play ? Tone::Play : Tone::Simulate);
}

} // namespace ou::editor
