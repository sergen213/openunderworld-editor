// Editor-test steps and probes for the workflow tools (EditorTest.hpp lists them): layouts, Search Everywhere, themes,
// recent lists, the progress service. Steps call the same functions as the menus and the popup.
#include <algorithm>
#include <fstream>

#include <imgui.h>
#include <imgui_internal.h> // ImGuiWindow dock state

#include "editor/EditorContext.hpp"
#include "editor/Layouts.hpp"
#include "editor/Progress.hpp"
#include "editor/SearchEverywhere.hpp"
#include "editor/TestModule.hpp"
#include "editor/Themes.hpp"

namespace ou::editor {
namespace {

std::vector<SearchResult> lastSearch; // the last "search" step's results

// Mean luminance (0..255) of a P6 screenshot outside the viewport's scene rectangle: the editor's own UI.
nlohmann::json uiMean(const EditorContext& ctx, const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::string magic;
    int w = 0, h = 0, maxval = 0;
    if (!(in >> magic >> w >> h >> maxval) || magic != "P6" || maxval != 255 || w <= 0 || h <= 0) return nullptr;
    in.get();
    std::vector<uint8_t> rgb(size_t(w) * size_t(h) * 3);
    if (!in.read(reinterpret_cast<char*>(rgb.data()), std::streamsize(rgb.size()))) return nullptr;
    const auto inScene = [&](int x, int y) {
        if (!ctx.sceneRect) return false;
        const auto& r = *ctx.sceneRect;
        return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
    };
    double sum = 0, n = 0;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (!inScene(x, y)) {
                const uint8_t* c = &rgb[(size_t(y) * size_t(w) + size_t(x)) * 3];
                sum += 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2], ++n;
            }
    return n ? sum / n : 0.0;
}

} // namespace

static std::optional<std::string> workflowStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    if (d == "layout") {
        if (s.contains("preset")) return applyPreset(ctx, s["preset"]);
        if (s.contains("save")) return saveLayout(ctx, s["save"]);
        if (s.contains("load")) return loadLayout(ctx, s["load"]);
        if (s.contains("delete")) return deleteLayout(ctx, s["delete"]);
        return std::string("layout needs preset, save, load or delete");
    }
    if (d == "search") { // the popup's results for "query"; "act": the n-th result of "kind" (or of all) as Enter does
        lastSearch = searchEverywhere(ctx, s.value("query", ""));
        if (!s.contains("act")) return std::string();
        std::vector<const SearchResult*> pick;
        for (const auto& r : lastSearch)
            if (!s.contains("kind") || s["kind"] == kindName(r.kind)) pick.push_back(&r);
        const size_t i = s["act"].get<size_t>();
        if (i >= pick.size()) return "search: no result " + std::to_string(i) + " for " + s.value("query", "");
        return activate(ctx, *pick[i]);
    }
    return std::nullopt;
}

static std::string workflowCheck(const std::string& d, const nlohmann::json& s) {
    if (d == "search" && s.contains("act") && !s["act"].is_number_unsigned()) return "search: act is a result index";
    return "";
}

static std::optional<nlohmann::json> workflowProbe(EditorContext& ctx, const std::string& n) {
    if (n == "layout.current") return currentLayout(ctx);
    if (n.starts_with("layout.docked:")) { // the panel's window sits in a dock node of the editor's dockspace
        const ImGuiWindow* w = ImGui::FindWindowByName(n.substr(14).c_str());
        return w && w->DockNode && w->DockIsActive;
    }
    if (n == "layouts.saved") return savedLayouts(ctx);
    if (n == "theme") return std::string(themes()[size_t(currentTheme())].id);
    if (n == "search.open") return searchOpen();
    if (n == "search.results") return lastSearch.size();
    if (n.starts_with("search.first")) { // search.first (label) | search.first.<Kind> (that kind's first label)
        const std::string kind = n.size() > 13 ? n.substr(13) : "";
        for (const auto& r : lastSearch)
            if (kind.empty() || kind == kindName(r.kind)) return r.label;
        return nullptr;
    }
    if (n == "search.kinds") { // the kinds present, in result order
        std::vector<std::string> k;
        for (const auto& r : lastSearch)
            if (k.empty() || k.back() != kindName(r.kind)) k.push_back(kindName(r.kind));
        return k;
    }
    if (n == "recent.levels") return ctx.prefs.recent("/recent/levels");
    if (n == "recent.assets") return ctx.prefs.recent("/content/recent");
    if (n == "progress.tasks") {
        std::vector<std::string> l;
        for (const auto& t : progressTasks(ctx)) l.push_back(t.label);
        return l;
    }
    if (n.starts_with("progress.seen:")) { // a task whose label starts so was shown (status bar / loading screen)
        const std::string p = n.substr(14);
        return std::ranges::any_of(progressSeen(), [&](const std::string& s) { return s.starts_with(p); });
    }
    if (n.starts_with("ui.mean:")) return uiMean(ctx, n.substr(8));
    return std::nullopt;
}

const TestModuleRegistration kWorkflowTests{{.name = "workflow",
                                             .order = 1000,
                                             .steps = {"layout", "search"},
                                             .step = workflowStep,
                                             .probe = workflowProbe,
                                             .check = workflowCheck}};

} // namespace ou::editor
