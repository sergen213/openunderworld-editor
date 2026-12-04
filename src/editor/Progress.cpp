// Long operations in progress (Progress.hpp).
#include "editor/Progress.hpp"

#include <algorithm>
#include <cstdio>

#include <imgui.h>

#include "editor/Content.hpp"
#include "editor/EditorContext.hpp"
#include "editor/LevelTools.hpp"

namespace ou::editor {
namespace {

std::vector<std::string> seen;

} // namespace

std::vector<ProgressTask> progressTasks(EditorContext& ctx) {
    std::vector<ProgressTask> out;
    if (ctx.levelLoading()) out.push_back({"Loading level " + ctx.editUnit, 0, 0});
    if (const auto& L = ctx.levelTools) {
        const auto& p = L->palette;
        if (p.started() && !p.ready()) out.push_back({"Scanning placement palette", p.unitsDone(), p.unitsTotal()});
        if (L->preview) out.push_back({"Capturing level preview " + L->preview->unit, 0, 0});
    }
    if (const auto& c = ctx.content) {
        if (c->catalog.built())
            if (const size_t pending = c->catalog.scanPending()) out.push_back({"Scanning asset headers", c->catalog.headersRead(), c->catalog.headersRead() + pending});
        if (const size_t n = c->thumbnails.pending()) out.push_back({"Rendering thumbnails (" + std::to_string(n) + " left)", 0, 0});
    }
    return out;
}

void drawProgress(EditorContext& ctx) {
    for (const auto& t : progressTasks(ctx)) {
        const std::string kind = t.label.substr(0, t.label.find(" (")); // "Rendering thumbnails (3 left)" -> one entry
        if (std::ranges::find(seen, kind) == seen.end()) seen.push_back(kind);
        ImGui::Separator();
        ImGui::TextUnformatted(t.label.c_str());
        char overlay[48] = "";
        float fraction = -float(ImGui::GetTime()); // ImGui's indeterminate bar: a negative fraction animates
        if (t.total) fraction = float(double(t.done) / double(t.total)), std::snprintf(overlay, sizeof overlay, "%zu / %zu", t.done, t.total);
        ImGui::ProgressBar(fraction, {110, ImGui::GetTextLineHeight()}, overlay);
    }
}

const std::vector<std::string>& progressSeen() { return seen; }

} // namespace ou::editor
