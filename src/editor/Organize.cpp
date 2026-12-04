#include "editor/Organize.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <set>
#include <variant>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "edit/Clipboard.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/EditorContext.hpp"
#include "editor/LevelTools.hpp"
#include "editor/Widgets.hpp"
#include "script/Script.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

using nlohmann::json;
constexpr const char* kAxes[] = {"X", "Y", "Z"};
constexpr int kCategories = int(edit::Category::Portal) + 1;

// The selection's keys in one unit, or why not.
std::variant<std::vector<edit::Key>, std::string> sameUnit(const EditorContext& ctx) {
    const auto& keys = ctx.selection.keys();
    if (keys.empty()) return std::string("nothing selected");
    for (const auto& k : keys)
        if (k.unit != keys.front().unit) return std::string("the selection spans units (their frames differ): select in one unit");
    return keys;
}

void settingsChanged(EditorContext& ctx) { ctx.settingsDirty = true; }

json& settings(EditorContext& ctx) { return ctx.project->settings(); }

std::string blockedOrEmpty(EditorContext& ctx) {
    if (std::string why = ctx.editBlocked(); !why.empty()) return why;
    return ctx.selection.keys().empty() ? "Select instances first (Outliner)." : "";
}

// Tags of one key changed by `f` (each key its own array): one undo step.
std::string editTags(EditorContext& ctx, const std::function<void(json& tags)>& f) {
    if (std::string why = blockedOrEmpty(ctx); !why.empty()) return why;
    ctx.edits->beginBatch();
    for (const auto& k : ctx.selection.keys()) {
        json t = ctx.meta(k).value("tags", json::array());
        if (!t.is_array()) t = json::array();
        f(t);
        if (const auto r = ctx.edits->setMeta(std::span(&k, 1), "tags", t.empty() ? json() : t); !r.ok) return ctx.edits->endBatch("", false), r.error;
    }
    ctx.edits->endBatch("Tags");
    return "";
}

void selectWhere(EditorContext& ctx, const std::function<bool(const edit::Instance&, const json& meta)>& keep) {
    ctx.selection.clear();
    for (const auto& in : ctx.instances.all())
        if (keep(in, ctx.meta(in.key))) ctx.selection.add(in.key);
}

std::string restoreSet(EditorContext& ctx, const std::string& name, size_t* missing = nullptr) {
    const auto keys = edit::selectionSet(settings(ctx), name);
    if (keys.empty()) return "no selection set " + name;
    ctx.refreshInstances();
    ctx.selection.clear();
    size_t gone = 0;
    for (const auto& k : keys)
        if (ctx.instances.find(k)) ctx.selection.add(k);
        else ++gone;
    if (missing) *missing = gone;
    if (gone) ctx.notify.warn(std::to_string(gone) + " member(s) of " + name + " are not in the loaded units");
    return "";
}

const char* toName(edit::AlignTo t) { return t == edit::AlignTo::Min ? "min" : t == edit::AlignTo::Max ? "max" : "centre"; }

} // namespace

bool hiddenByLayer(const EditorContext& ctx, const json& meta) { return ctx.project && edit::layerHidden(ctx.project->settings(), meta); }

std::string copySelection(EditorContext& ctx) {
    if (!ctx.edits || !ctx.project) return "Open a project first.";
    auto c = edit::copyItems(*ctx.edits, *ctx.project, ctx.selection.keys());
    if (auto* why = std::get_if<std::string>(&c)) return *why;
    auto& L = level(ctx);
    L.clipboard = std::get<json>(c).dump(1);
    ImGui::SetClipboardText(L.clipboard.c_str());
    return "";
}

std::string pasteClipboard(EditorContext& ctx, std::optional<glm::vec3> world) {
    if (std::string why = ctx.editBlocked(); !why.empty()) return why;
    auto& L = level(ctx);
    const char* sys = ImGui::GetClipboardText();
    const std::string text = sys && *sys ? sys : L.clipboard;
    const auto& u = ctx.host->world->currentUnit();
    const auto r = edit::pasteItems(*ctx.edits, text, u.data.name, world.value_or(ctx.camera.pivot()) - u.offset);
    if (!ctx.report(r)) return r.error;
    ctx.selection.clear();
    for (const auto& k : r.created) ctx.selection.add(k);
    return "";
}

std::string replaceSelection(EditorContext& ctx, uint16_t objectId) {
    if (std::string why = blockedOrEmpty(ctx); !why.empty()) return why;
    edit::Result out;
    ctx.edits->beginBatch();
    for (const auto& k : ctx.selection.keys()) {
        if (k.kind != edit::Kind::Intro) return ctx.edits->endBatch("", false), "only placed objects (intros) have a type: " + k.local() + " is not one";
        const auto r = ctx.edits->setProperty(k, "objectId", objectId);
        if (!r.ok) return ctx.edits->endBatch("", false), r.error;
        if (const edit::Instance* in = ctx.instances.find(k); in && (in->scriptId || in->scripted))
            out.warnings.push_back(k.local() + " keeps its intro script and data, written for " + in->typeName);
    }
    ctx.edits->endBatch("Replace with object " + std::to_string(objectId));
    ctx.report(out);
    return "";
}

std::string arrangeSelection(EditorContext& ctx, ArrangeOp op, int axis, edit::AlignTo to) {
    if (std::string why = blockedOrEmpty(ctx); !why.empty()) return why;
    auto keys = sameUnit(ctx);
    if (auto* why = std::get_if<std::string>(&keys)) return *why;
    const auto& ks = std::get<std::vector<edit::Key>>(keys);
    std::vector<edit::Transform> ts;
    for (const auto& k : ks) {
        const auto t = ctx.edits->transform(k);
        if (!t) return k.local() + " has no transform (portals stay where they are)";
        ts.push_back(*t);
    }
    if ((op == ArrangeOp::Distribute) && ts.size() < 3) return "distribute needs 3 or more instances";
    auto& L = level(ctx);
    const auto out = op == ArrangeOp::Align        ? edit::align(ts, axis, to)
                     : op == ArrangeOp::Distribute ? edit::distribute(ts, axis)
                     : op == ArrangeOp::Mirror     ? edit::mirror(ts, axis)
                                                   : edit::randomise(ts, L.random, L.seed++);
    const auto r = ctx.edits->setTransform(ks, out);
    return ctx.report(r) ? "" : r.error;
}

const std::string& scriptBase(EditorContext& ctx, const edit::Instance& in) {
    static const std::string none;
    if (!in.scriptId || !ctx.host || !ctx.host->world) return none;
    auto& cache = level(ctx).scriptBases;
    const auto key = std::pair(in.key.unit, in.scriptId);
    if (const auto it = cache.find(key); it != cache.end()) return it->second;
    std::string base;
    for (const auto& u : ctx.host->world->units()) {
        if (u.data.name != in.key.unit || !u.data.drm) continue;
        const cdc::Drm& drm = *u.data.drm;
        uint32_t id = in.scriptId;
        for (int depth = 0; depth < 16 && id && base.empty(); ++depth) { // up the super types to the native one
            uint32_t next = 0;
            for (uint32_t i = 0; i < drm.sections.size(); ++i)
                if (drm.sections[i].type == cdc::SectionType::Script && drm.sections[i].id == id) try {
                        const auto t = script::parseScriptType(drm, i);
                        base = t.nativeName, next = t.superId;
                    } catch (const cdc::FormatError&) {}
            id = next;
        }
    }
    return cache[key] = base;
}

bool outlinerFilterBar(EditorContext& ctx) {
    auto& L = level(ctx);
    edit::Filter& F = L.filter;
    const edit::Filter before = F;
    ImGui::SetNextItemWidth(-200);
    ImGui::InputTextWithHint("##filter", "Search names, types, ids", &F.text);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(95);
    const int all = (1 << kCategories) - 1, shown = std::popcount(F.categories & uint32_t(all));
    const std::string preview = shown == kCategories ? "All kinds" : std::to_string(shown) + " kinds";
    if (ImGui::BeginCombo("##cats", preview.c_str())) {
        if (ImGui::SmallButton("All")) F.categories = UINT32_MAX;
        ImGui::SameLine();
        if (ImGui::SmallButton("None")) F.categories = 0;
        for (int c = 0; c < kCategories; ++c) {
            bool on = F.categories >> c & 1;
            if (ImGui::Checkbox(edit::categoryName(edit::Category(c)), &on)) F.categories ^= 1u << c;
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Which categories are listed.");
    ImGui::SameLine();
    const bool more = !F.unit.empty() || !F.tag.empty() || !F.layer.empty() || F.modifiedOnly || !F.scriptType.empty();
    if (ImGui::Button(more ? "Filters*" : "Filters")) ImGui::OpenPopup("##filters");
    ImGui::SetItemTooltip("Layer, unit, tag, modified only, script type; saved filters.");
    if (ImGui::BeginPopup("##filters")) {
        const auto combo = [](const char* label, std::string& v, const std::vector<std::string>& options, const char* any) {
            ImGui::SetNextItemWidth(200);
            if (ImGui::BeginCombo(label, v.empty() ? any : v.c_str())) {
                if (ImGui::Selectable(any, v.empty())) v.clear();
                for (const auto& o : options)
                    if (ImGui::Selectable(o.c_str(), o == v)) v = o;
                ImGui::EndCombo();
            }
        };
        std::vector<std::string> units, layerNames, tagNames;
        if (ctx.host && ctx.host->world)
            for (const auto& u : ctx.host->world->units()) units.push_back(u.data.name);
        if (ctx.project) {
            for (const auto& l : edit::layers(ctx.project->settings(), &*ctx.project)) layerNames.push_back(l.name);
            tagNames = edit::tags(*ctx.project);
        }
        combo("Layer", F.layer, layerNames, "Any layer");
        combo("Unit", F.unit, units, "Any unit");
        combo("Tag", F.tag, tagNames, "Any tag");
        std::set<std::string> bases;
        for (const auto& in : ctx.instances.all())
            if (const auto& b = scriptBase(ctx, in); !b.empty()) bases.insert(b);
        std::vector<std::string> scripts{"none", "any"};
        scripts.insert(scripts.end(), bases.begin(), bases.end());
        combo("Script type", F.scriptType, scripts, "Any or none");
        ImGui::SetItemTooltip("none: no intro script; any: a script; else the script's native base type.");
        ImGui::Checkbox("Modified only", &F.modifiedOnly);
        ImGui::SetItemTooltip("Only instances the project changes (moved, set, added, deleted, reshaped).");
        if (ImGui::Button("Reset")) F = {};
        ImGui::Separator();
        if (!ctx.project) ImGui::TextDisabled("Saved filters are project settings: open a project.");
        else {
            static std::string name;
            ImGui::SetNextItemWidth(140);
            ImGui::InputTextWithHint("##name", "filter name", &name);
            ImGui::SameLine();
            ImGui::BeginDisabled(name.empty());
            if (ImGui::Button("Save")) edit::saveFilter(settings(ctx), name, F), settingsChanged(ctx);
            ImGui::SetItemTooltip("%s", name.empty() ? "Type a filter name first." : "Saves the current filters under this name (project settings).");
            ImGui::EndDisabled();
            for (const auto& n : edit::filterNames(settings(ctx))) {
                ImGui::PushID(n.c_str());
                if (ImGui::Selectable(n.c_str(), false, ImGuiSelectableFlags_AllowOverlap, {140, 0})) F = *edit::savedFilter(settings(ctx), n);
                ImGui::SameLine();
                if (ImGui::SmallButton("x")) edit::removeFilter(settings(ctx), n), settingsChanged(ctx);
                ImGui::PopID();
            }
        }
        ImGui::EndPopup();
    }
    return !(F == before);
}

void organizePanel(EditorContext& ctx) {
    auto& L = level(ctx);
    const std::string blocked = blockedOrEmpty(ctx);
    const auto run = [&](const std::string& why) {
        if (!why.empty()) ctx.notify.warn(why);
    };
    const auto tip = [&](const char* what) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", blocked.empty() ? what : blocked.c_str());
    };
    if (ImGui::CollapsingHeader("Arrange", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::BeginDisabled(!ctx.project || !ctx.edits);
        const char* noEdits = !ctx.project ? "Open a project first." : !ctx.edits ? "No level is open for editing." : nullptr;
        if (ImGui::Button("Copy")) run(copySelection(ctx));
        ImGui::SetItemTooltip("%s", noEdits ? noEdits : "The selected objects as JSON on the clipboard (Ctrl+C): paste into this or another unit / project.");
        ImGui::SameLine();
        if (ImGui::Button("Paste")) run(pasteClipboard(ctx));
        ImGui::SetItemTooltip("%s", noEdits ? noEdits
                                            : "New objects from the clipboard in the current unit at the camera pivot (Ctrl+V). Objects that need their own unit's intro data or script paste only there.");
        ImGui::EndDisabled();
        ImGui::SameLine();
        const edit::PlaceType* t = L.selected ? L.palette.find(*L.selected) : nullptr;
        ImGui::BeginDisabled(!blocked.empty() || !t);
        if (ImGui::Button(t ? ("Replace with " + t->name).c_str() : "Replace with palette type")) run(replaceSelection(ctx, t->objectId));
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", !blocked.empty() ? blocked.c_str() : !t ? "Select a type in the Placement panel first." : "The selected objects become this type, kept where they are (one undo step).");
        ImGui::BeginDisabled(!blocked.empty());
        for (int a = 0; a < 3; ++a) {
            ImGui::PushID(a);
            ImGui::Text("%s", kAxes[a]);
            for (const auto to : {edit::AlignTo::Min, edit::AlignTo::Centre, edit::AlignTo::Max}) {
                ImGui::SameLine();
                if (ImGui::SmallButton(toName(to))) run(arrangeSelection(ctx, ArrangeOp::Align, a, to));
                tip("Aligns the pivots on this axis (selection in one unit).");
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("distribute")) run(arrangeSelection(ctx, ArrangeOp::Distribute, a));
            tip("Even spacing between the outermost two along this axis (3 or more).");
            ImGui::SameLine();
            if (ImGui::SmallButton("mirror")) run(arrangeSelection(ctx, ArrangeOp::Mirror, a));
            tip("Mirrors positions and facing through the selection's centre on this axis.");
            ImGui::PopID();
        }
        ImGui::SetNextItemWidth(180);
        ImGui::DragFloat3("Rotation +/- deg", &L.random.rotationDeg.x, 1, 0, 180, "%.0f");
        tip("Randomise's rotation range per axis.");
        ImGui::SetNextItemWidth(180);
        ImGui::DragFloatRange2("Scale", &L.random.scaleMin, &L.random.scaleMax, 0.01f, 0.05f, 20, "%.2f");
        tip("Randomise's scale factor range.");
        if (ImGui::Button("Randomise")) run(arrangeSelection(ctx, ArrangeOp::Randomise, 0));
        tip("Adds a random rotation within the ranges and multiplies the scale by a random factor (one undo step).");
        ImGui::EndDisabled();
    }
    if (!ctx.project) {
        ImGui::TextDisabled("Layers, tags, selection sets: open a project.");
    } else {
        if (ImGui::CollapsingHeader("Layers", ImGuiTreeNodeFlags_DefaultOpen)) {
            static std::string name;
            ImGui::SetNextItemWidth(140);
            ImGui::InputTextWithHint("##layer", "new layer", &name);
            ImGui::SameLine();
            ImGui::BeginDisabled(name.empty());
            if (ImGui::Button("Add")) edit::setLayer(settings(ctx), {name}), settingsChanged(ctx), name.clear();
            ImGui::SetItemTooltip("%s", name.empty() ? "Type a layer name first." : "Adds the layer (project settings).");
            ImGui::EndDisabled();
            if (ImGui::BeginTable("##layers", 5, ImGuiTableFlags_RowBg)) {
                for (auto l : edit::layers(settings(ctx), &*ctx.project)) {
                    ImGui::PushID(l.name.c_str());
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn(), ImGui::TextUnformatted(l.name.c_str());
                    bool shown = !l.hidden;
                    ImGui::TableNextColumn();
                    if (ImGui::Checkbox("##vis", &shown)) l.hidden = !shown, edit::setLayer(settings(ctx), l), settingsChanged(ctx);
                    ImGui::SetItemTooltip("Shown in the editor viewport (the game always shows it).");
                    ImGui::TableNextColumn();
                    if (ImGui::Checkbox("##lock", &l.locked)) edit::setLayer(settings(ctx), l), settingsChanged(ctx);
                    ImGui::SetItemTooltip("Locked: its instances refuse moves, property edits and deletion.");
                    ImGui::TableNextColumn();
                    ImGui::BeginDisabled(!blocked.empty());
                    if (ImGui::SmallButton("Assign")) ctx.report(ctx.edits->setMeta(ctx.selection.keys(), "layer", l.name));
                    tip("Puts the selection on this layer.");
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Select")) selectWhere(ctx, [&](const edit::Instance&, const json& m) { return m.value("layer", "") == l.name; });
                    ImGui::TableNextColumn();
                    if (ImGui::SmallButton("x")) edit::removeLayer(settings(ctx), l.name), settingsChanged(ctx);
                    ImGui::SetItemTooltip("Forgets the layer's visibility and lock (instances keep naming it).");
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::BeginDisabled(!blocked.empty());
            if (ImGui::Button("Clear layer of selection")) ctx.report(ctx.edits->setMeta(ctx.selection.keys(), "layer", json()));
            tip("The selection leaves its layer.");
            ImGui::EndDisabled();
        }
        if (ImGui::CollapsingHeader("Tags")) {
            static std::string tag;
            ImGui::SetNextItemWidth(140);
            ImGui::InputTextWithHint("##tag", "tag", &tag);
            ImGui::BeginDisabled(!blocked.empty() || tag.empty());
            ImGui::SameLine();
            const auto tagTip = [&](const char* what) {
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", !blocked.empty() ? blocked.c_str() : tag.empty() ? "Type a tag first." : what);
            };
            if (ImGui::Button("Tag selection")) run(editTags(ctx, [&](json& t) { if (std::ranges::find(t, json(tag)) == t.end()) t.push_back(tag); }));
            tagTip("Adds this tag to the selected instances.");
            ImGui::SameLine();
            if (ImGui::Button("Untag")) run(editTags(ctx, [&](json& t) { t.erase(std::remove(t.begin(), t.end(), json(tag)), t.end()); }));
            tagTip("Removes this tag from the selected instances.");
            ImGui::EndDisabled();
            for (const auto& t : edit::tags(*ctx.project)) {
                ImGui::PushID(t.c_str());
                if (ImGui::SmallButton(t.c_str()))
                    selectWhere(ctx, [&](const edit::Instance&, const json& m) {
                        return m.contains("tags") && m["tags"].is_array() && std::ranges::find(m["tags"], json(t)) != m["tags"].end();
                    });
                ImGui::SetItemTooltip("Selects every instance with this tag.");
                ImGui::SameLine();
                ImGui::PopID();
            }
            ImGui::NewLine();
        }
        if (ImGui::CollapsingHeader("Selection sets")) {
            static std::string name;
            ImGui::SetNextItemWidth(140);
            ImGui::InputTextWithHint("##set", "set name", &name);
            ImGui::SameLine();
            ImGui::BeginDisabled(name.empty() || ctx.selection.keys().empty());
            if (ImGui::Button("Save selection")) edit::saveSelectionSet(settings(ctx), name, ctx.selection.keys()), settingsChanged(ctx);
            ImGui::SetItemTooltip("%s", name.empty() ? "Type a set name first." : ctx.selection.keys().empty() ? "Select instances first." : "Saves the selection under this name (project settings).");
            ImGui::EndDisabled();
            for (const auto& n : edit::selectionSetNames(settings(ctx))) {
                ImGui::PushID(n.c_str());
                if (ImGui::Selectable(n.c_str(), false, ImGuiSelectableFlags_AllowOverlap, {160, 0})) run(restoreSet(ctx, n));
                ImGui::SameLine();
                ImGui::TextDisabled("%zu", edit::selectionSet(settings(ctx), n).size());
                ImGui::SameLine();
                if (ImGui::SmallButton("x")) edit::removeSelectionSet(settings(ctx), n), settingsChanged(ctx);
                ImGui::PopID();
            }
        }
    }
    if (ImGui::CollapsingHeader("Level sections", ImGuiTreeNodeFlags_DefaultOpen) && ctx.host && ctx.host->world) {
        ImGui::TextDisabled("Units stream around the player (World::streamAround): Open makes a unit the current one.");
        const auto& w = *ctx.host->world;
        std::set<std::string> loaded;
        for (const auto& u : w.units()) loaded.insert(u.data.name);
        for (const auto& u : w.units()) {
            ImGui::PushID(u.data.name.c_str());
            const bool current = &u == &w.currentUnit();
            if (ImGui::TreeNodeEx("##unit", ImGuiTreeNodeFlags_DefaultOpen, "%s%s  (%zu portals)", u.data.name.c_str(), current ? "  [current]" : "",
                                  u.data.portals.size())) {
                for (size_t i = 0; i < u.data.portals.size(); ++i) {
                    const auto& p = u.data.portals[i];
                    ImGui::PushID(int(i));
                    ImGui::Text("-> %s%s", p.toUnit.c_str(), loaded.contains(p.toUnit) ? "  (loaded)" : "");
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Focus")) {
                        const glm::vec3 c = (glm::vec3(p.min[0], p.min[1], p.min[2]) + glm::vec3(p.max[0], p.max[1], p.max[2])) * 0.5f + u.offset;
                        ctx.camera.lookAt(c + glm::vec3(600, -600, 400), c);
                    }
                    ImGui::SetItemTooltip("The editor camera looks at this portal.");
                    ImGui::SameLine();
                    ImGui::BeginDisabled(ctx.mode != Mode::Edit);
                    if (ImGui::SmallButton("Open")) ctx.openLevel(p.toUnit);
                    ImGui::EndDisabled();
                    ImGui::SetItemTooltip("%s", ctx.mode != Mode::Edit ? "Stop Play / Simulate first." : "Loads this unit as the current one (its neighbours stream in).");
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    }
}

void registerOrganizeCommands(CommandRegistry& r) {
    const auto selected = [](EditorContext& c) { return blockedOrEmpty(c); };
    r.add({"edit.copy", "Copy", "Edit", ImGuiMod_Ctrl | ImGuiKey_C, "The selected objects as JSON on the clipboard (paste into any unit or project).",
           [](EditorContext& c) { return !c.project ? std::string("Open a project first.") : c.selection.keys().empty() ? "Select instances first (Outliner)." : ""; },
           [](EditorContext& c) {
               if (const std::string why = copySelection(c); !why.empty()) c.notify.warn(why);
           }});
    r.add({"edit.paste", "Paste", "Edit", ImGuiMod_Ctrl | ImGuiKey_V, "New objects from the clipboard in the current unit at the camera pivot.",
           [](EditorContext& c) { return c.editBlocked(); },
           [](EditorContext& c) {
               if (const std::string why = pasteClipboard(c); !why.empty()) c.notify.warn(why);
           }});
    for (int a = 0; a < 3; ++a) {
        const std::string ax = std::string(1, char('x' + a));
        for (const auto to : {edit::AlignTo::Min, edit::AlignTo::Centre, edit::AlignTo::Max})
            r.add({"arrange.align-" + ax + "-" + toName(to), "Align " + std::string(kAxes[a]) + " " + toName(to), "Arrange", ImGuiKey_None,
                   "Aligns the selected pivots on " + std::string(kAxes[a]) + ".", selected, [a, to](EditorContext& c) {
                       if (const std::string why = arrangeSelection(c, ArrangeOp::Align, a, to); !why.empty()) c.notify.warn(why);
                   }});
        r.add({"arrange.distribute-" + ax, "Distribute " + std::string(kAxes[a]), "Arrange", ImGuiKey_None,
               "Spaces the selected pivots evenly along " + std::string(kAxes[a]) + ".", selected, [a](EditorContext& c) {
                   if (const std::string why = arrangeSelection(c, ArrangeOp::Distribute, a); !why.empty()) c.notify.warn(why);
               }});
        r.add({"arrange.mirror-" + ax, "Mirror " + std::string(kAxes[a]), "Arrange", ImGuiKey_None,
               "Mirrors the selection through its centre on " + std::string(kAxes[a]) + ".", selected, [a](EditorContext& c) {
                   if (const std::string why = arrangeSelection(c, ArrangeOp::Mirror, a); !why.empty()) c.notify.warn(why);
               }});
    }
    r.add({"arrange.randomise", "Randomise Rotation / Scale", "Arrange", ImGuiKey_None, "Random rotation and scale within the Organize panel's ranges.",
           selected, [](EditorContext& c) {
               if (const std::string why = arrangeSelection(c, ArrangeOp::Randomise, 0); !why.empty()) c.notify.warn(why);
           }});
}

static std::optional<std::string> organizeTestStep(EditorContext& ctx, const std::string& d, const json& s) {
    const auto res = [](const std::string& why) { return std::optional(why); };
    if (d == "copy") return res(copySelection(ctx));
    if (d == "paste") {
        std::optional<glm::vec3> at;
        if (s.contains("position")) at = glm::vec3(s["position"][0].get<float>(), s["position"][1].get<float>(), s["position"][2].get<float>());
        return res(pasteClipboard(ctx, at));
    }
    if (d == "clipboard-text") { // what another session / project left on the clipboard
        level(ctx).clipboard = s.at("text").is_string() ? s["text"].get<std::string>() : s["text"].dump();
        ImGui::SetClipboardText(level(ctx).clipboard.c_str());
        return res("");
    }
    if (d == "replace") {
        auto& L = level(ctx, true);
        L.palette.wait();
        const edit::PlaceType* t = s.contains("name") ? nullptr : L.palette.find(s.at("objectId").get<uint16_t>());
        if (s.contains("name"))
            for (const auto& x : L.palette.types())
                if (x.name == s["name"].get<std::string>()) t = &x;
        if (!t) return res("no palette type " + (s.contains("name") ? s["name"].dump() : s["objectId"].dump()));
        return res(replaceSelection(ctx, t->objectId));
    }
    if (d == "arrange") {
        const std::string op = s.at("op");
        const int axis = s.value("axis", 0);
        if (op == "randomise") {
            auto& L = level(ctx);
            if (s.contains("rotationDeg")) L.random.rotationDeg = {s["rotationDeg"][0], s["rotationDeg"][1], s["rotationDeg"][2]};
            if (s.contains("scale")) L.random.scaleMin = s["scale"][0], L.random.scaleMax = s["scale"][1];
            if (s.contains("seed")) L.seed = s["seed"];
        }
        const std::string to = s.value("to", "centre");
        return res(arrangeSelection(ctx, op == "align" ? ArrangeOp::Align : op == "distribute" ? ArrangeOp::Distribute : op == "mirror" ? ArrangeOp::Mirror : ArrangeOp::Randomise,
                                    axis, to == "min" ? edit::AlignTo::Min : to == "max" ? edit::AlignTo::Max : edit::AlignTo::Centre));
    }
    if (d == "layer") {
        if (!ctx.project) return res("no project");
        const std::string name = s.at("name");
        auto ls = edit::layers(settings(ctx), &*ctx.project);
        edit::Layer l{name};
        if (const auto it = std::ranges::find(ls, name, &edit::Layer::name); it != ls.end()) l = *it;
        if (s.value("remove", false)) return edit::removeLayer(settings(ctx), name), settingsChanged(ctx), res("");
        l.hidden = s.value("hidden", l.hidden), l.locked = s.value("locked", l.locked);
        edit::setLayer(settings(ctx), l), settingsChanged(ctx);
        if (s.value("assign", false)) {
            const auto r = ctx.edits->setMeta(ctx.selection.keys(), "layer", name);
            if (!r.ok) return res(r.error);
        }
        if (s.value("select", false)) selectWhere(ctx, [&](const edit::Instance&, const json& m) { return m.value("layer", "") == name; });
        return res("");
    }
    if (d == "tag") {
        if (s.contains("add")) {
            const std::string t = s["add"];
            return res(editTags(ctx, [&](json& a) { if (std::ranges::find(a, json(t)) == a.end()) a.push_back(t); }));
        }
        if (s.contains("remove")) {
            const std::string t = s["remove"];
            return res(editTags(ctx, [&](json& a) { a.erase(std::remove(a.begin(), a.end(), json(t)), a.end()); }));
        }
        const std::string t = s.at("select");
        selectWhere(ctx, [&](const edit::Instance&, const json& m) { return m.contains("tags") && std::ranges::find(m["tags"], json(t)) != m["tags"].end(); });
        return res("");
    }
    if (d == "selection-set") {
        if (!ctx.project) return res("no project");
        if (s.contains("save")) return edit::saveSelectionSet(settings(ctx), s["save"], ctx.selection.keys()), settingsChanged(ctx), res("");
        if (s.contains("remove")) return edit::removeSelectionSet(settings(ctx), s["remove"]), settingsChanged(ctx), res("");
        return res(restoreSet(ctx, s.at("restore")));
    }
    if (d == "outliner-filter") {
        auto& F = level(ctx).filter;
        if (s.value("reset", false)) F = {};
        if (s.contains("load")) {
            const auto f = ctx.project ? edit::savedFilter(settings(ctx), s["load"]) : std::nullopt;
            if (!f) return res("no saved filter " + s["load"].dump());
            F = *f;
        }
        if (s.contains("set")) {
            json j = edit::filterJson(F);
            j.update(s["set"]);
            F = edit::filterFrom(j);
        }
        if (s.contains("save")) {
            if (!ctx.project) return res("no project");
            edit::saveFilter(settings(ctx), s["save"], F), settingsChanged(ctx);
        }
        return res("");
    }
    if (d == "section-open") { // {"unit"} or {"neighbourOf": unit, "index": n}: the n-th portal's unit of a loaded unit
        std::string unit = s.value("unit", "");
        if (s.contains("neighbourOf"))
            for (const auto& u : ctx.host->world->units())
                if (u.data.name == s["neighbourOf"].get<std::string>() && s.value("index", 0) < int(u.data.portals.size()))
                    unit = u.data.portals[size_t(s.value("index", 0))].toUnit;
        if (unit.empty()) return res("no such unit / portal");
        return ctx.openLevel(unit), res("");
    }
    return std::nullopt;
}

static std::optional<json> organizeTestProbe(EditorContext& ctx, const std::string& n) {
    const auto keyAt = [&](std::string_view rest, size_t& used) -> const edit::Key* {
        const size_t i = std::stoul(std::string(rest), &used);
        return i < ctx.selection.keys().size() ? &ctx.selection.keys()[i] : nullptr;
    };
    const auto starts = [&](std::string_view p) { return n.starts_with(p); };
    if (n == "clipboard.items") {
        const char* sys = ImGui::GetClipboardText();
        const json j = json::parse(sys && *sys ? sys : level(ctx).clipboard, nullptr, false);
        return j.is_object() && j.contains("items") ? json(j["items"].size()) : json();
    }
    if (n == "outliner.matches") {
        size_t count = 0;
        for (const auto& in : ctx.instances.all())
            count += edit::passes(level(ctx).filter, in, ctx.meta(in.key), ctx.project ? &*ctx.project : nullptr, scriptBase(ctx, in));
        return count;
    }
    if (n == "outliner.filter") return edit::filterJson(level(ctx).filter);
    if (n == "layers.count") return ctx.project ? json(edit::layers(settings(ctx), &*ctx.project).size()) : json();
    if (n == "selectionSets.count") return ctx.project ? json(edit::selectionSetNames(settings(ctx)).size()) : json();
    if (starts("selectionSet.")) return ctx.project ? json(edit::selectionSet(settings(ctx), n.substr(13)).size()) : json();
    if (n == "sections.units") return ctx.host && ctx.host->world ? json(ctx.host->world->units().size()) : json();
    if (starts("sections.") && ctx.host && ctx.host->world) { // sections.<unit>.portals
        const std::string unit = n.substr(9, n.rfind('.') - 9);
        for (const auto& u : ctx.host->world->units())
            if (u.data.name == unit) return json(u.data.portals.size());
        return json();
    }
    // org.sorted.<position|rotation|scale>.<axis>: the selection's values (unit frame; rotation in degrees), sorted,
    // rounded to 0.01 (independent of the selection's order)
    if (starts("org.sorted.") && ctx.edits) {
        const std::string rest = n.substr(11);
        const std::string field = rest.substr(0, rest.find('.'));
        const int axis = rest.back() - '0';
        if (axis < 0 || axis > 2) return json();
        std::vector<double> v;
        for (const auto& k : ctx.selection.keys())
            if (const auto t = ctx.edits->transform(k)) {
                const float x = field == "position" ? t->position[axis] : field == "rotation" ? glm::degrees(t->rotation[axis]) : t->scale[axis];
                v.push_back(std::round(double(x) * 100) / 100);
            }
        std::ranges::sort(v);
        return v;
    }
    // org.<field>.<selection index>[.axis]: position / rotation (degrees) / scale of the index-th selected key (unit
    // frame), objectId, layer, tags count, hidden (incl. its layer), locked (incl. its layer)
    if (starts("org.")) {
        const std::string rest = n.substr(4);
        const size_t dot = rest.find('.');
        if (dot == std::string::npos) return json();
        const std::string field = rest.substr(0, dot);
        size_t used = 0;
        const edit::Key* k = keyAt(std::string_view(rest).substr(dot + 1), used);
        if (!k || !ctx.edits) return json();
        const std::string tail = rest.substr(dot + 1 + used);
        const int axis = tail.size() > 1 ? tail[1] - '0' : 0;
        const json m = ctx.meta(*k);
        if (field == "objectId")
            if (const auto u = ctx.edits->effectiveUnit(k->unit))
                for (const auto& in : u->intros)
                    if (in.uniqueId == k->id) return json(in.objectId);
        if (field == "layer") return m.value("layer", json());
        if (field == "type")
            if (const edit::Instance* in = ctx.instances.find(*k)) return in->typeName;
        if (field == "tags") return m.contains("tags") ? json(m["tags"].size()) : json(0);
        if (field == "hidden") return m.value("hidden", false) || hiddenByLayer(ctx, m);
        if (field == "locked") return ctx.edits->locked(*k);
        const auto t = ctx.edits->transform(*k);
        if (!t || axis < 0 || axis > 2) return json();
        if (field == "position") return t->position[axis];
        if (field == "rotation") return glm::degrees(t->rotation[axis]);
        if (field == "scale") return t->scale[axis];
    }
    return std::nullopt;
}

const TestModuleRegistration kOrganizeTests{{.name = "organize",
                                             .order = 800,
                                             .steps = {"copy", "paste", "clipboard-text", "replace", "arrange", "layer", "tag",
                                                       "selection-set", "outliner-filter", "section-open"},
                                             .step = organizeTestStep,
                                             .probe = organizeTestProbe}};

} // namespace ou::editor
