// Shared bits of the runtime panels (Player, Camera, Triggers & Events, Enemies, Runtime Stats).
#pragma once

#include <string>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/RuntimeLog.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {

// An intro uid as a selectable cell (spanning the row in a table): clicked, it becomes the selection. Highlighted while
// it is the primary selection.
inline bool uidCell(EditorContext& ctx, int32_t uid, const std::string& label, bool spanRow = true) {
    const edit::Key* k = ctx.selection.primary();
    const bool selected = k && k->kind == edit::Kind::Intro && int32_t(k->id) == uid;
    ImGui::PushID(uid);
    const bool clicked = ImGui::Selectable(label.c_str(), selected, spanRow ? ImGuiSelectableFlags_SpanAllColumns : 0);
    ImGui::PopID();
    if (clicked) selectRuntimeUid(ctx, uid);
    ImGui::SetItemTooltip("Click: select intro %d (Outliner, Details).", uid);
    return clicked;
}

// The panels' first line: what the values are (the authored level never ticked, or the run's last tick).
inline void runtimeHeader(const EditorContext& ctx) {
    const game::World& w = *ctx.host->world;
    const ImVec4 c = modeColour(ctx.mode == Mode::Edit, ctx.mode == Mode::Play, ctx.paused);
    if (ctx.mode == Mode::Edit)
        ImGui::TextColored(c, "Edit: the loaded level before any tick (Play / Simulate to watch it run)");
    else
        ImGui::TextColored(c, "%s tick %llu%s", ctx.mode == Mode::Play ? "Play" : "Simulate", (unsigned long long)w.ticks(), ctx.paused ? " (paused)" : "");
}

constexpr ImGuiTableFlags kRuntimeTable = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
                                          ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;

} // namespace ou::editor
