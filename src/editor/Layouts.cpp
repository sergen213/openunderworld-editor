// Workspace layouts (Layouts.hpp).
#include "editor/Layouts.hpp"

#include <algorithm>
#include <optional>

#include <imgui.h>

#include "editor/CommandRegistry.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

const std::set<std::string> kDefault{"Viewport", "Outliner", "Details", "Content Browser", "Log", "History", "World Settings"};
std::optional<std::string> pendingPreset; // applyPreset's, for the next buildDefaultLayout
std::optional<std::string> pendingLoad;   // loadLayout's, for applyPendingLayout

nlohmann::json all(const EditorContext& ctx) { return ctx.prefs.get("/layouts", nlohmann::json::object()); }
const LayoutPreset* preset(const std::string& id) {
    const auto& p = layoutPresets();
    const auto it = std::ranges::find_if(p, [&](const LayoutPreset& x) { return id == x.id; });
    return it == p.end() ? nullptr : &*it;
}

} // namespace

const std::vector<LayoutPreset>& layoutPresets() {
    static const std::vector<LayoutPreset> p{
        {"level-design", "Level Design", {"Viewport", "Outliner", "Details", "Content Browser", "Placement", "Organize", "History", "World Settings"}},
        {"lighting", "Lighting & Rendering", {"Viewport", "Outliner", "Details", "Lighting", "Environment", "Rendering", "Materials", "Water", "Log"}},
        {"gameplay", "Gameplay", {"Viewport", "Outliner", "Details", "Triggers & Events", "Event Graph", "Interaction", "Enemies", "Player", "Log"}},
        {"debugging", "Debugging / Profiling", {"Viewport", "Outliner", "Details", "Log", "Console", "Profiler", "Runtime Stats", "Validation", "Physics"}},
        {"ai-assist", "AI Assist", {"Viewport", "AI Agent", "Details", "Log", "History"}},
        {"animation-audio", "Animation & Audio", {"Viewport", "Outliner", "Details", "Animation", "Audio", "Effects", "Content Browser"}},
    };
    return p;
}

std::set<std::string> takeLayoutPanels(EditorContext& ctx) {
    const LayoutPreset* p = pendingPreset ? preset(*pendingPreset) : nullptr;
    ctx.prefs.set("/layout/current", p ? p->id : "default");
    pendingPreset.reset();
    return p ? std::set<std::string>(p->panels.begin(), p->panels.end()) : kDefault;
}

std::string applyPreset(EditorContext& ctx, const std::string& id) {
    if (!preset(id)) return "no layout preset " + id;
    pendingPreset = id, pendingLoad.reset();
    ctx.resetLayout = true;
    return "";
}

std::string saveLayout(EditorContext& ctx, const std::string& name) {
    if (name.empty() || name.size() > 64) return "A layout name has 1 to 64 characters.";
    nlohmann::json panels = nlohmann::json::object();
    for (const auto& p : ctx.panels) panels[p->id()] = p->visible;
    auto j = all(ctx);
    j[name] = {{"ini", ImGui::SaveIniSettingsToMemory()}, {"panels", panels}};
    ctx.prefs.set("/layouts", j);
    ctx.prefs.set("/layout/current", "user:" + name);
    return "";
}

std::string loadLayout(EditorContext& ctx, const std::string& name) {
    if (!all(ctx).contains(name)) return "no saved layout " + name;
    pendingLoad = name, pendingPreset.reset();
    return "";
}

std::string deleteLayout(EditorContext& ctx, const std::string& name) {
    auto j = all(ctx);
    if (!j.erase(name)) return "no saved layout " + name;
    ctx.prefs.set("/layouts", j);
    if (currentLayout(ctx) == "user:" + name) ctx.prefs.set("/layout/current", "");
    return "";
}

std::vector<std::string> savedLayouts(const EditorContext& ctx) {
    std::vector<std::string> out;
    for (const auto& [name, v] : all(ctx).items()) out.push_back(name);
    return out;
}

std::string currentLayout(const EditorContext& ctx) { return ctx.prefs.get("/layout/current", std::string()); }

void applyPendingLayout(EditorContext& ctx) {
    if (!pendingLoad) return;
    const std::string name = *pendingLoad;
    pendingLoad.reset();
    const auto j = all(ctx).value(name, nlohmann::json::object());
    const std::string ini = j.value("ini", "");
    // The docking handler clears the dock nodes and rebuilds them from the blob; windows take their saved dock ids.
    ImGui::LoadIniSettingsFromMemory(ini.c_str(), ini.size());
    const auto panels = j.value("panels", nlohmann::json::object());
    for (const auto& p : ctx.panels)
        if (p->closable() && panels.contains(p->id())) p->visible = panels[p->id()].get<bool>();
    ctx.resetLayout = false;
    ctx.prefs.set("/layout/current", "user:" + name);
}

void layoutMenu(EditorContext& ctx) {
    if (!ImGui::BeginMenu("Layouts")) return;
    CommandRegistry& c = ctx.commands;
    for (const auto& p : layoutPresets()) c.menuItem(std::string("window.layout-") + p.id, ctx);
    ImGui::Separator();
    const auto saved = savedLayouts(ctx);
    const std::string cur = currentLayout(ctx);
    for (const auto& name : saved)
        if (ImGui::MenuItem((name + "##saved").c_str(), nullptr, cur == "user:" + name))
            if (const auto why = loadLayout(ctx, name); !why.empty()) ctx.notify.error(why);
    if (saved.empty()) ImGui::TextDisabled("No saved layouts (Save Layout As...)");
    c.menuItem("window.save-layout", ctx);
    if (ImGui::BeginMenu("Delete Saved Layout", !saved.empty())) {
        for (const auto& name : saved)
            if (ImGui::MenuItem((name + "##delete").c_str())) deleteLayout(ctx, name);
        ImGui::EndMenu();
    }
    if (saved.empty()) ImGui::SetItemTooltip("No saved layouts.");
    ImGui::Separator();
    c.menuItem("window.reset-layout", ctx);
    ImGui::EndMenu();
}

void registerLayoutCommands(CommandRegistry& r) {
    for (const auto& p : layoutPresets()) {
        std::string tip = std::string("The default dock arrangement with these panels open: ");
        for (const char* id : p.panels) tip += std::string(id) + (id == p.panels.back() ? "." : ", ");
        r.add({std::string("window.layout-") + p.id, std::string(p.name) + " Layout", "Window", ImGuiKey_None, tip, {},
               [id = std::string(p.id)](EditorContext& c) { applyPreset(c, id); },
               [id = std::string(p.id)](EditorContext& c) { return currentLayout(c) == id; }});
    }
    r.add({"window.save-layout", "Save Layout As...", "Window", ImGuiKey_None,
           "Saves the current docking and open panels under a name (Window > Layouts; kept in the editor preferences).", {},
           [](EditorContext& c) {
               c.prompt = EditorContext::Prompt{"Save Layout", "Name of the layout (an existing one is replaced)", "", true, {"Save", "Cancel"},
                                                [](EditorContext& x, size_t b, const std::string& text) {
                                                    if (b != 0) return;
                                                    if (const auto why = saveLayout(x, text); !why.empty()) x.notify.error(why);
                                                    else x.notify.info("Layout saved: " + text);
                                                }};
           }});
}

} // namespace ou::editor
