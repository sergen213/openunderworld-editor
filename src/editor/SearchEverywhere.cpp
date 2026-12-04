// Search Everywhere (SearchEverywhere.hpp).
#include "editor/SearchEverywhere.hpp"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <sstream>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/Content.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

using Kind = SearchResult::Kind;

struct State {
    bool open = false, focus = false;
    std::string query, shownFor = "\x01"; // shownFor: the query `results` were made for
    std::vector<SearchResult> results;
    int index = 0;
    uint64_t madeFrame = 0;
    double lastShift = -1; // ImGui time of the last lone Shift press
} S;

bool icontains(std::string_view hay, std::string_view word) {
    return std::ranges::search(hay, word, [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }).begin() != hay.end();
}

std::vector<std::string> words(const std::string& q) {
    std::istringstream in(q);
    std::vector<std::string> out;
    for (std::string w; in >> w;) out.push_back(w);
    return out;
}

void prefLeaves(const nlohmann::json& j, const std::string& at, std::vector<std::pair<std::string, std::string>>& out) {
    for (const auto& [k, v] : j.items()) {
        if (k == "layouts") continue; // ini blobs: Window > Layouts lists them
        if (v.is_object()) prefLeaves(v, at + "/" + k, out);
        else {
            std::string s = v.dump();
            if (s.size() > 60) s = s.substr(0, 57) + "...";
            out.push_back({at + "/" + k, s});
        }
    }
}

} // namespace

const char* kindName(Kind k) {
    switch (k) {
    case Kind::Command: return "Command";
    case Kind::Panel: return "Panel";
    case Kind::Level: return "Level";
    case Kind::Instance: return "Instance";
    case Kind::Asset: return "Asset";
    case Kind::Preference: return "Preference";
    }
    return "";
}

std::vector<SearchResult> searchEverywhere(EditorContext& ctx, const std::string& query, size_t perKind) {
    std::vector<SearchResult> out;
    const auto w = words(query);
    size_t n = 0; // of the current kind
    const auto add = [&](Kind k, std::string label, std::string detail, std::string target) {
        if (n >= perKind) return;
        for (const auto& x : w)
            if (!icontains(kindName(k), x) && !icontains(label, x) && !icontains(detail, x) && !icontains(target, x)) return;
        out.push_back({k, std::move(label), std::move(detail), std::move(target)}), ++n;
    };
    ContentServices* content = ctx.content.get(); // made by the Content Browser; levels and assets come from its catalog
    if (w.empty()) { // what was used last
        for (const auto& u : ctx.prefs.recent("/recent/levels")) add(Kind::Level, u, "recent level", u);
        n = 0;
        if (content)
            for (const auto& id : content->recent(ctx))
                if (const edit::Asset* a = content->catalog.find(id)) add(Kind::Asset, a->name, "recent asset", a->id);
        return out;
    }
    for (const auto& c : ctx.commands.all()) add(Kind::Command, c.category + ": " + CommandRegistry::labelNow(c, ctx), CommandRegistry::chordName(c.shortcut), c.id);
    n = 0;
    for (const auto& p : ctx.panels) add(Kind::Panel, p->id(), p->visible ? "open" : "closed", p->id());
    n = 0;
    if (content)
        for (const auto& a : content->catalog.assets())
            if (a.kind == edit::AssetKind::Unit) add(Kind::Level, a.name, a.folder, a.name);
    n = 0;
    for (const auto& in : ctx.instances.all()) {
        const std::string key = in.key.unit + "/" + in.key.local();
        add(Kind::Instance, in.name, in.typeName.empty() || in.typeName == in.name ? key : in.typeName + "  " + key, key);
    }
    n = 0;
    if (content) {
        for (const auto& a : content->catalog.assets())
            if (a.kind != edit::AssetKind::Unit) add(Kind::Asset, a.name, a.folder, a.id);
        for (const auto& a : content->catalog.projectFiles()) add(Kind::Asset, a.name, a.folder, a.id);
    }
    n = 0;
    std::vector<std::pair<std::string, std::string>> prefs;
    prefLeaves(ctx.prefs.get("", nlohmann::json::object()), "", prefs);
    for (auto& [ptr, value] : prefs) add(Kind::Preference, ptr, value, ptr);
    return out;
}

std::string activate(EditorContext& ctx, const SearchResult& r) {
    const auto show = [&](const char* id) {
        Panel* p = ctx.panel(id);
        if (p) p->visible = true, ImGui::SetWindowFocus(id);
        return p;
    };
    switch (r.kind) {
    case Kind::Command:
        return ctx.commands.execute(r.target, ctx);
    case Kind::Panel:
        return show(r.target.c_str()) ? "" : "no panel " + r.target;
    case Kind::Level:
        if (ctx.mode != Mode::Edit) return "Stop Play / Simulate first.";
        ctx.openLevel(r.target);
        return "";
    case Kind::Instance: {
        const auto slash = r.target.find('/');
        const auto k = slash == std::string::npos ? std::nullopt : edit::Key::parseLocal(r.target.substr(0, slash), r.target.substr(slash + 1));
        if (!k || !ctx.instances.find(*k)) return "the instance " + r.target + " is not loaded";
        ctx.selection.select(*k);
        ctx.focusSelection();
        return "";
    }
    case Kind::Asset: {
        ContentServices& c = content(ctx);
        const edit::Asset* a = c.catalog.find(r.target);
        if (!a) return "no asset " + r.target;
        c.selected = a->id, c.browse.folder = a->folder, c.browse.search.clear(), c.focus = true;
        c.touch(ctx, a->id);
        show("Content Browser");
        return "";
    }
    case Kind::Preference:
        show("Console");
        return ctx.console.execute(ctx, "get " + r.target) ? "" : "the preference " + r.target + " cannot be read";
    }
    return "";
}

void openSearch() { S.open = S.focus = true, S.query.clear(), S.shownFor = "\x01", S.index = 0; }
bool searchOpen() { return S.open; }

void drawSearch(EditorContext& ctx) {
    // Shift twice within 0.4 s with no other key between: like the IDEs' Search Everywhere.
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput && !S.open) {
        bool shift = false, other = false;
        for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) // mouse buttons are keys too: a click resets
            if (ImGui::IsKeyPressed(ImGuiKey(k), false))
                (k == ImGuiKey_LeftShift || k == ImGuiKey_RightShift || k == ImGuiKey_ReservedForModShift ? shift : other) = true;
        if (other) S.lastShift = -1;
        else if (shift) {
            if (S.lastShift >= 0 && ImGui::GetTime() - S.lastShift < 0.4) openSearch(), S.lastShift = -1;
            else S.lastShift = ImGui::GetTime();
        }
    }
    if (!S.open) return;
    if (S.query != S.shownFor || ctx.frames - S.madeFrame > 30) { // the index and catalog change under it: refreshed now and then
        if (S.query != S.shownFor) S.index = 0;
        S.results = searchEverywhere(ctx, S.query), S.shownFor = S.query, S.madeFrame = ctx.frames;
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.12f}, ImGuiCond_Always, {0.5f, 0});
    ImGui::SetNextWindowSize({std::min(720.0f, vp->Size.x * 0.85f), 0});
    if (S.focus) ImGui::SetNextWindowFocus();
    ImGui::Begin("Search Everywhere", &S.open,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool enter = ImGui::InputTextWithHint("##search", "Search commands, panels, levels, instances, assets, preferences", &S.query,
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    const int count = int(S.results.size());
    const bool down = ImGui::IsKeyPressed(ImGuiKey_DownArrow), up = ImGui::IsKeyPressed(ImGuiKey_UpArrow);
    if (down && count) S.index = std::min(S.index + 1, count - 1);
    if (up) S.index = std::max(S.index - 1, 0);
    std::optional<SearchResult> run;
    if (enter && S.index < count) run = S.results[size_t(S.index)];
    int rows = std::max(count, 1); // results plus a header row per kind
    for (int i = 0; i < count; ++i) rows += i == 0 || S.results[size_t(i)].kind != S.results[size_t(i - 1)].kind;
    if (ImGui::BeginChild("##results", {0, std::min(18.0f, float(rows)) * ImGui::GetTextLineHeightWithSpacing()})) {
        std::optional<Kind> group;
        for (int i = 0; i < count; ++i) {
            const SearchResult& r = S.results[size_t(i)];
            if (r.kind != group) group = r.kind, ImGui::SeparatorText(kindName(r.kind));
            ImGui::PushID(i);
            if (ImGui::Selectable(r.label.c_str(), i == S.index)) run = r;
            if (i == S.index && (down || up)) ImGui::SetScrollHereY();
            ImGui::PopID();
            if (!r.detail.empty())
                ImGui::GetWindowDrawList()->AddText({ImGui::GetItemRectMax().x - ImGui::CalcTextSize(r.detail.c_str()).x - ImGui::GetStyle().ScrollbarSize, ImGui::GetItemRectMin().y},
                                                    ImGui::GetColorU32(ImGuiCol_TextDisabled), r.detail.c_str());
        }
        if (!count) ImGui::TextDisabled(S.query.empty() ? "Type to search. (No recent levels or assets yet.)" : "Nothing matches.");
    }
    ImGui::EndChild();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) || (!S.focus && !ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))) S.open = false;
    S.focus = false;
    ImGui::End();
    if (run) {
        S.open = false;
        if (const auto why = activate(ctx, *run); !why.empty()) ctx.notify.error(why);
    }
}

void registerSearchCommands(CommandRegistry& r) {
    r.add({"tools.search", "Search Everywhere...", "Tools", ImGuiMod_Ctrl | ImGuiKey_T,
           "Finds commands, panels, levels, instances, assets and preferences; Enter acts on the result (also Shift twice).", {},
           [](EditorContext&) { openSearch(); }});
}

} // namespace ou::editor
