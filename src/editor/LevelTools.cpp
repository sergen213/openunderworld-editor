#include "editor/LevelTools.hpp"
#include "editor/Levels.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <SDL3/SDL.h>
#include <glm/gtc/matrix_transform.hpp>
#include <imgui.h>
#include <ImGuizmo.h>

#include "editor/EditorContext.hpp"
#include "formats/Overrides.hpp"
#include "script/Script.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {

LevelServices& level(EditorContext& ctx, bool scan) {
    if (!ctx.levelTools) ctx.levelTools = std::make_shared<LevelServices>();
    // the scan (once per install, cached) starts with the first user of the palette, not with the viewport's tools
    if (scan && ctx.host && ctx.host->bigfile && !ctx.levelTools->palette.started())
        ctx.levelTools->palette.start(*ctx.host->bigfile, Preferences::configDir() / "palette-cache.json");
    return *ctx.levelTools;
}

nlohmann::json shapeJson(const formats::TriggerShape& s) {
    return {{"type", s.type}, {"half", {s.half[0], s.half[1], s.half[2]}}, {"radius", s.radius}, {"oneSided", s.oneSided}};
}

namespace {

formats::TriggerShape shapeFrom(const nlohmann::json& j) {
    formats::TriggerShape s;
    s.type = j.value("type", uint8_t(1));
    if (j.contains("half"))
        for (int i = 0; i < 3; ++i) s.half[size_t(i)] = j["half"][size_t(i)].get<float>();
    s.radius = j.value("radius", 0.0f), s.oneSided = j.value("oneSided", false);
    return s;
}

const game::LoadedUnit* loadedUnit(EditorContext& ctx, const std::string& unit) {
    for (const auto& u : ctx.host->world->units())
        if (u.data.name == unit) return &u;
    return nullptr;
}

// The 12 edges of the shape at `world`, projected (empty when a corner is behind the camera).
std::vector<std::pair<glm::vec2, glm::vec2>> outline(EditorContext& ctx, const formats::TriggerShape& s, const glm::mat4& world) {
    std::vector<glm::vec3> pts;
    std::vector<std::pair<int, int>> edges;
    if (s.type == 2) { // three circles
        for (int a = 0; a < 3; ++a)
            for (int i = 0; i < 24; ++i) {
                const float t = float(i) / 24 * 6.2831853f;
                glm::vec3 p(0);
                p[(a + 1) % 3] = std::cos(t) * s.radius, p[(a + 2) % 3] = std::sin(t) * s.radius;
                pts.push_back(p);
                edges.emplace_back(a * 24 + i, a * 24 + (i + 1) % 24);
            }
    } else {
        const glm::vec3 h(s.half[0], s.type == 3 ? 0 : s.half[1], s.half[2]);
        for (int i = 0; i < 8; ++i) pts.emplace_back(i & 1 ? h.x : -h.x, i & 2 ? h.y : -h.y, i & 4 ? h.z : -h.z);
        for (int i = 0; i < 8; ++i)
            for (int b = 1; b < 8; b <<= 1)
                if (!(i & b)) edges.emplace_back(i, i | b);
    }
    std::vector<std::optional<glm::vec2>> sp;
    for (const auto& p : pts) sp.push_back(ctx.toScreen(glm::vec3(world * glm::vec4(p, 1))));
    std::vector<std::pair<glm::vec2, glm::vec2>> out;
    for (const auto& [a, b] : edges)
        if (sp[size_t(a)] && sp[size_t(b)]) out.emplace_back(*sp[size_t(a)], *sp[size_t(b)]);
    return out;
}

// The handles of a shape: {local point, local axis direction}; handle index = axis * 2 + negative side.
std::vector<std::pair<int, std::pair<glm::vec3, glm::vec3>>> handles(const formats::TriggerShape& s) {
    std::vector<std::pair<int, std::pair<glm::vec3, glm::vec3>>> out;
    if (s.type == 2) return {{0, {glm::vec3(s.radius, 0, 0), glm::vec3(1, 0, 0)}}};
    for (int a = 0; a < 3; ++a) {
        if (s.type == 3 && a == 1) continue; // a plane: its local XZ rectangle
        for (int neg = 0; neg < 2; ++neg) {
            glm::vec3 d(0);
            d[a] = neg ? -1.f : 1.f;
            out.push_back({a * 2 + neg, {d * s.half[size_t(a)], d}});
        }
    }
    return out;
}

struct HandleSpot {
    int handle;
    glm::vec2 screen, dir;
    float pixelsPerUnit;
};
std::vector<HandleSpot> handleSpots(EditorContext& ctx, const TriggerRow& row, const formats::TriggerShape& s) {
    std::vector<HandleSpot> out;
    for (const auto& [h, pd] : handles(s)) {
        const glm::vec3 p(row.world * glm::vec4(pd.first, 1)), q(row.world * glm::vec4(pd.first + pd.second * 10.0f, 1));
        const auto a = ctx.toScreen(p), b = ctx.toScreen(q);
        if (!a || !b || glm::length(*b - *a) < 1e-3f) continue;
        out.push_back({h, *a, glm::normalize(*b - *a), glm::length(*b - *a) / 10});
    }
    return out;
}

formats::TriggerShape dragged(const LevelServices::HandleDrag& d, glm::vec2 mouse) {
    formats::TriggerShape s = d.start;
    const float delta = glm::dot(mouse - d.from, d.dir) / d.pixelsPerUnit;
    if (s.type == 2) s.radius = std::max(1.0f, s.radius + delta);
    else s.half[size_t(d.handle / 2)] = std::max(1.0f, s.half[size_t(d.handle / 2)] + delta); // symmetric about the origin
    return s;
}

// Test pointer for the trigger-handle step: the last position it moved the mouse to.
std::optional<glm::vec2> testPointer;

} // namespace

std::optional<TriggerRow> triggerRow(EditorContext& ctx, const edit::Key& key) {
    if (key.kind != edit::Kind::Intro || !ctx.host || !ctx.host->world) return std::nullopt;
    const game::LoadedUnit* lu = loadedUnit(ctx, key.unit);
    if (!lu || !lu->data.drm) return std::nullopt;
    const auto u = ctx.edits ? ctx.edits->effectiveUnit(key.unit) : ctx.originals ? ctx.originals(key.unit) : std::nullopt;
    if (!u) return std::nullopt;
    const auto in = std::ranges::find(u->intros, int32_t(key.id), &formats::Intro::uniqueId);
    if (in == u->intros.end()) return std::nullopt;
    TriggerRow r;
    r.key = key;
    const nlohmann::json rec = ctx.project ? ctx.project->document(key.unit).get("triggers", std::to_string(key.id)) : nlohmann::json();
    const script::Object* o = ctx.host->world->script().find(int32_t(key.id));
    if (o && o->kind != script::Kind::Volume && o->kind != script::Kind::Plane) return std::nullopt;
    const auto name = ctx.objectList.find(in->objectId);
    r.plane = o ? o->kind == script::Kind::Plane : rec.is_object() ? rec["values"].value("type", 1) == 3 : name != ctx.objectList.end() && name->second == "triggerplane";
    if (!o && rec.is_null() && (name == ctx.objectList.end() || (!name->second.ends_with("triggervolume") && name->second != "triggerplane"))) return std::nullopt;
    if (in->data && in->data->section < lu->data.drm->sections.size()) {
        const auto& d = lu->data.drm->sections[in->data->section].data;
        if (in->data->offset <= d.size()) r.original = formats::TriggerShape::read(std::span(d).subspan(in->data->offset), r.plane);
    }
    if (rec.is_object() && rec.contains("values")) r.shape = shapeFrom(rec["values"]), r.overridden = true;
    else if (r.original) r.shape = *r.original;
    else return std::nullopt;
    r.world = glm::translate(glm::mat4(1), lu->offset) * edit::toMatrix({{in->position[0], in->position[1], in->position[2]},
                                                                         {in->rotation[0], in->rotation[1], in->rotation[2]}, glm::vec3(1)});
    return r;
}

std::string setTriggerShape(EditorContext& ctx, const TriggerRow& row, std::optional<formats::TriggerShape> s) {
    if (std::string why = ctx.editBlocked(); !why.empty()) return why;
    if (ctx.edits->locked(row.key)) return row.key.local() + " is locked";
    if (s && s->type != 3 && row.plane) return "a trigger plane keeps a plane shape";
    if (s && (s->type == 3) != row.plane) return "a trigger volume takes a box or a sphere";
    const auto r = ctx.edits->setTrigger(row.key.unit, int32_t(row.key.id), row.original ? shapeJson(*row.original) : nlohmann::json(), "",
                                         s ? shapeJson(*s) : nlohmann::json());
    return ctx.report(r) ? "" : r.error;
}

std::optional<glm::vec3> placementPoint(EditorContext& ctx, glm::vec2 logical) {
    const auto ray = ctx.rayAt(logical);
    if (!ray) return std::nullopt;
    if (const auto hit = ctx.pickRay(*ray)) return hit->point;
    return ray->origin + ray->dir * 1000.0f;
}

std::string placeObject(EditorContext& ctx, uint16_t objectId, glm::vec3 world, float yaw) {
    if (std::string why = ctx.editBlocked(); !why.empty()) return why;
    auto& L = level(ctx, true);
    L.palette.poll();
    const edit::PlaceType* t = L.palette.find(objectId);
    if (!t) return L.palette.ready() ? "object " + std::to_string(objectId) + " is placed by no unit" : "the palette scan has not reached this type yet";
    const auto& u = ctx.host->world->currentUnit();
    const edit::PlaceHow how = edit::placeHow(*t, u.data.name);
    if (how.mode == edit::PlaceHow::Mode::None) return t->name + ": " + how.note;
    if (ctx.view.snapGrid && ctx.view.grid > 0)
        for (int a = 0; a < 2; ++a) world[a] = std::round(world[a] / ctx.view.grid) * ctx.view.grid;
    std::array<uint8_t, 4> flags = t->flags;
    if (how.mode == edit::PlaceHow::Mode::Copy)
        if (const auto eu = ctx.edits->effectiveUnit(u.data.name))
            if (const auto src = std::ranges::find(eu->intros, how.copyOf, &formats::Intro::uniqueId); src != eu->intros.end())
                std::copy_n(src->flags, 4, flags.begin());
    flags[1] &= uint8_t(~0x10);        // the scale bit: the record's scale decides
    flags[2] &= uint8_t(~(0x82 | 0x10)); // not dormant, not hidden: a placed instance is introduced with its unit
    nlohmann::json trigger;
    if (edit::needsTriggerShape(*t))
        trigger = shapeJson(t->runtime == "plane" ? formats::TriggerShape{3, {200, 0, 200}, 0, false} : formats::TriggerShape{1, {200, 200, 200}, 150, false});
    const auto r = ctx.edits->place(u.data.name, objectId, {world - u.offset, glm::vec3(0, 0, yaw), glm::vec3(1)},
                                    how.mode == edit::PlaceHow::Mode::Copy ? std::optional(how.copyOf) : std::nullopt, flags, trigger);
    if (!ctx.report(r)) return r.error;
    if (!r.created.empty()) ctx.selection.select(r.created.front());
    return "";
}

bool viewportLevelInput(EditorContext& ctx, glm::vec2 at, glm::vec2 size) {
    auto& L = level(ctx);
    L.palette.poll();
    const ImVec2 m = ImGui::GetMousePos();
    const glm::vec2 mouse(m.x, m.y);
    // ctx.viewportHovered is false on the frame a click activates the scene button: test the window and rectangle
    const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && mouse.x >= at.x && mouse.y >= at.y &&
                         mouse.x < at.x + size.x && mouse.y < at.y + size.y;
    bool took = false;
    if (ImGui::BeginDragDropTarget()) { // a palette row dropped on the scene
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("OU_PLACE_TYPE"); p && p->DataSize == sizeof(uint16_t)) {
            uint16_t id = 0;
            std::memcpy(&id, p->Data, sizeof id);
            if (const auto pt = placementPoint(ctx, mouse))
                if (const std::string why = placeObject(ctx, id, *pt); !why.empty()) ctx.notify.warn(why);
        }
        ImGui::EndDragDropTarget();
        took = true;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (L.armed) {
        const edit::PlaceType* t = L.palette.find(*L.armed);
        dl->AddText({at.x + 8, at.y + size.y - 22}, IM_COL32(255, 220, 120, 255),
                    ("Click to place " + (t ? t->name : std::string("?")) + " (Shift: keep placing; Esc / right click: stop)").c_str());
        if (hovered) {
            took = true;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                if (const auto pt = placementPoint(ctx, mouse))
                    if (const std::string why = placeObject(ctx, *L.armed, *pt); !why.empty()) ctx.notify.warn(why);
                if (!ImGui::GetIO().KeyShift) L.armed.reset();
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                L.armed.reset();
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) L.armed.reset();
    }
    if (levelViewportTools(ctx, at, size, hovered)) took = true; // Levels.cpp: measurement, bounds, preview captures
    // Trigger handles of the primary selection.
    L.handleLines = 0;
    const edit::Key* primary = ctx.selection.primary();
    const auto row = primary && ctx.editBlocked().empty() ? triggerRow(ctx, *primary) : std::nullopt;
    if (!row || (L.drag && L.drag->key != row->key)) {
        L.drag.reset();
        return took;
    }
    const formats::TriggerShape shown = L.drag ? dragged(*L.drag, mouse) : row->shape;
    if (L.drag) L.drag->now = shown;
    // the selected trigger's shape (the runtime outlines exist only once the world ticks); thicker while dragged
    for (const auto& [a, b] : outline(ctx, shown, row->world)) dl->AddLine({a.x, a.y}, {b.x, b.y}, IM_COL32(255, 210, 60, L.drag ? 255 : 170), L.drag ? 2.0f : 1.0f);
    const auto spots = handleSpots(ctx, *row, shown);
    const HandleSpot* hover = nullptr;
    for (const auto& s : spots) {
        const bool over = glm::distance(s.screen, mouse) < 9;
        if (over && !ImGuizmo::IsUsing()) hover = &s;
        dl->AddCircleFilled({s.screen.x, s.screen.y}, over || (L.drag && L.drag->handle == s.handle) ? 7.0f : 5.0f, IM_COL32(255, 210, 60, 255));
        dl->AddCircle({s.screen.x, s.screen.y}, 7.0f, IM_COL32(0, 0, 0, 200));
        ++L.handleLines;
    }
    if (L.drag) {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { // released: one edit
            const auto d = *L.drag;
            L.drag.reset();
            if (!(d.now == d.start))
                if (const std::string why = setTriggerShape(ctx, *row, d.now); !why.empty()) ctx.notify.warn(why);
        }
        return true;
    }
    if (hover && hovered && !L.armed) {
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            L.drag = LevelServices::HandleDrag{row->key, hover->handle, row->shape, row->shape, hover->screen, hover->dir, hover->pixelsPerUnit};
        ImGui::SetTooltip("Drag to resize (symmetric about the trigger's origin)");
        return true;
    }
    return took;
}

void triggerDetails(EditorContext& ctx, const edit::Instance& in, const std::string& blocked) {
    const auto row = triggerRow(ctx, in.key);
    if (!row || !ImGui::CollapsingHeader("Trigger shape", ImGuiTreeNodeFlags_DefaultOpen)) return;
    const std::string why = !blocked.empty() ? blocked : ctx.edits && ctx.edits->locked(in.key) ? in.key.local() + " is locked" : "";
    ImGui::BeginDisabled(!why.empty());
    const auto tip = [&] {
        if (!why.empty()) ImGui::SetItemTooltip("%s", why.c_str());
    };
    formats::TriggerShape s = row->shape;
    bool changed = false;
    if (row->plane) {
        ImGui::TextUnformatted("Plane (crossing the local XZ rectangle)");
        float hx[2] = {s.half[0], s.half[2]};
        ImGui::DragFloat2("Half size X / Z", hx, 2, 1, 1e6f, "%.1f");
        tip();
        if (ImGui::IsItemDeactivatedAfterEdit()) s.half[0] = hx[0], s.half[2] = hx[1], changed = true;
        if (ImGui::Checkbox("One-sided (local +Y crossings only)", &s.oneSided)) changed = true;
        tip();
    } else {
        int type = s.type == 2 ? 1 : 0;
        if (ImGui::Combo("Shape", &type, "Box\0Sphere\0")) {
            s.type = uint8_t(type + 1), changed = true;
            if (s.type == 2 && s.radius <= 0) s.radius = std::max({s.half[0], s.half[1], s.half[2], 100.0f});
        }
        tip();
        if (s.type == 1) {
            float h[3] = {s.half[0], s.half[1], s.half[2]};
            ImGui::DragFloat3("Half extents", h, 2, 1, 1e6f, "%.1f");
            tip();
            if (ImGui::IsItemDeactivatedAfterEdit()) s.half = {h[0], h[1], h[2]}, changed = true;
        } else {
            float r = s.radius;
            ImGui::DragFloat("Radius", &r, 2, 1, 1e6f, "%.1f");
            tip();
            if (ImGui::IsItemDeactivatedAfterEdit()) s.radius = r, changed = true;
        }
    }
    if (changed)
        if (const std::string e = setTriggerShape(ctx, *row, s); !e.empty()) ctx.notify.warn(e);
    if (row->original) {
        ImGui::BeginDisabled(!row->overridden);
        if (ImGui::SmallButton("Reset to the data's shape"))
            if (const std::string e = setTriggerShape(ctx, *row, std::nullopt); !e.empty()) ctx.notify.warn(e);
        ImGui::SetItemTooltip("%s", !why.empty() ? why.c_str() : !row->overridden ? "The shape is not overridden." : "Restores the shape from the level data.");
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled(row->overridden ? "overridden" : "the data's own");
    } else {
        ImGui::TextDisabled("Editor volume: its shape exists only as a trigger override.");
    }
    ImGui::EndDisabled();
    if (!why.empty()) ImGui::TextDisabled("%s", why.c_str());
    ImGui::TextDisabled("Drag the yellow handles in the viewport to resize. The test point is Lara + 200 up.");
}

// ---------------------------------------------------------------------------------------------------- tests

namespace {
const edit::PlaceType* typeByName(EditorContext& ctx, const nlohmann::json& s) {
    auto& L = level(ctx, true);
    L.palette.poll();
    if (s.contains("objectId")) return L.palette.find(s["objectId"].get<uint16_t>());
    if (s.contains("category")) { // the first type of that category placeable in the current unit ("mode": "blank" | "copy" narrows)
        const std::string unit = ctx.host->world->currentUnit().data.name, mode = s.value("mode", "");
        for (const auto& t : L.palette.types()) {
            if (edit::categoryName(t.category) != s["category"].get<std::string>()) continue;
            const auto h = edit::placeHow(t, unit);
            if (h.mode == edit::PlaceHow::Mode::None) continue;
            if (mode.empty() || mode == (h.mode == edit::PlaceHow::Mode::Copy ? "copy" : "blank")) return &t;
        }
        return nullptr;
    }
    const std::string n = s.value("name", "");
    for (const auto& t : L.palette.types())
        if (t.name == n) return &t;
    return nullptr;
}

// "sel" = the primary selection's uid (placed instances' uids are allocated at run time), else a number.
int32_t uidArg(EditorContext& ctx, const std::string& a) {
    if (a == "sel") return ctx.selection.primary() ? int32_t(ctx.selection.primary()->id) : 0;
    return std::stoi(a);
}

std::string pushMouse(EditorContext& ctx, glm::vec2 to, int button) { // button: 0 move, 1 press, 2 release
    SDL_Event e{};
    const SDL_WindowID id = SDL_GetWindowID(ctx.host->window);
    if (button == 0) {
        e.type = SDL_EVENT_MOUSE_MOTION, e.motion.windowID = id, e.motion.x = to.x, e.motion.y = to.y;
        e.motion.xrel = testPointer ? to.x - testPointer->x : 0, e.motion.yrel = testPointer ? to.y - testPointer->y : 0;
        testPointer = to;
    } else {
        e.type = button == 1 ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        e.button.windowID = id, e.button.down = button == 1, e.button.clicks = 1, e.button.button = SDL_BUTTON_LEFT;
        e.button.x = to.x, e.button.y = to.y;
    }
    return SDL_PushEvent(&e) ? "" : std::string("SDL_PushEvent: ") + SDL_GetError();
}
} // namespace

static std::optional<std::string> levelTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    if (d == "palette-wait") {
        level(ctx, true).palette.wait();
        return std::string();
    }
    if (d == "palette-place" || d == "palette-arm") { // {"name" | "objectId", "at": [fx, fy] | "position": [x, y, z] (world)}
        const edit::PlaceType* t = typeByName(ctx, s);
        if (!t) return "no palette type " + s.dump();
        if (d == "palette-arm") return level(ctx).armed = t->objectId, std::string();
        std::optional<glm::vec3> p;
        if (s.contains("position")) p = glm::vec3(s["position"][0].get<float>(), s["position"][1].get<float>(), s["position"][2].get<float>());
        else if (s.contains("atPlayer")) // Lara's position + an offset (world)
            p = ctx.host->world->player().state().pos + glm::vec3(s["atPlayer"][0].get<float>(), s["atPlayer"][1].get<float>(), s["atPlayer"][2].get<float>());
        else {
            const auto& vr = ctx.viewportRect;
            const auto f = s.value("at", nlohmann::json::array({0.5, 0.5}));
            p = placementPoint(ctx, {vr[0] + f[0].get<float>() * vr[2], vr[1] + f[1].get<float>() * vr[3]});
        }
        if (!p) return std::string("no placement point");
        return placeObject(ctx, t->objectId, *p, glm::radians(s.value("yawDeg", 0.0f)));
    }
    if (d == "set-trigger") { // primary: {"half": [3]} | {"radius": r} | {"type": n} | {"oneSided": b} | {"reset": true}
        const edit::Key* k = ctx.selection.primary();
        const auto row = k ? triggerRow(ctx, *k) : std::nullopt;
        if (!row) return std::string("no trigger selected");
        if (s.value("reset", false)) return setTriggerShape(ctx, *row, std::nullopt);
        formats::TriggerShape sh = row->shape;
        if (s.contains("half")) for (int i = 0; i < 3; ++i) sh.half[size_t(i)] = s["half"][size_t(i)].get<float>();
        if (s.contains("radius")) sh.radius = s["radius"].get<float>();
        if (s.contains("type")) sh.type = s["type"].get<uint8_t>();
        if (s.contains("oneSided")) sh.oneSided = s["oneSided"].get<bool>();
        return setTriggerShape(ctx, *row, sh);
    }
    if (d == "trigger-handle") { // real mouse events: {"handle": n, "press": true} (move there, press) | {"along": px} | {"release": true}
        const edit::Key* k = ctx.selection.primary();
        const auto row = k ? triggerRow(ctx, *k) : std::nullopt;
        if (s.value("release", false)) return testPointer ? pushMouse(ctx, *testPointer, 2) : std::string("no pointer");
        if (!row) return std::string("no trigger selected");
        const int h = s.value("handle", 0);
        const auto spots = handleSpots(ctx, *row, row->shape);
        const auto it = std::ranges::find(spots, h, &HandleSpot::handle);
        if (it == spots.end()) return "handle " + std::to_string(h) + " is not on screen";
        if (s.contains("along")) return pushMouse(ctx, it->screen + it->dir * s["along"].get<float>(), 0);
        if (std::string e = pushMouse(ctx, it->screen, 0); !e.empty()) return e;
        return s.value("press", false) ? pushMouse(ctx, it->screen, 1) : std::string();
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> levelTestProbe(EditorContext& ctx, const std::string& n) {
    if (n.starts_with("palette.")) {
        auto& L = level(ctx, true);
        L.palette.poll();
        const std::string f = n.substr(8);
        if (f == "ready") return L.palette.ready();
        if (f == "cached") return L.palette.cached();
        if (f == "types") return L.palette.types().size();
        if (f == "units") return L.palette.unitsTotal();
        if (f == "errors") return L.palette.errors().size();
        if (f == "armed") return L.armed ? nlohmann::json(*L.armed) : nlohmann::json();
        if (f.starts_with("count.")) { // types whose category is that name
            size_t c = 0;
            for (const auto& t : L.palette.types()) c += edit::categoryName(t.category) == f.substr(6);
            return c;
        }
        if (f.starts_with("type.")) { // palette.type.<name>.<field>
            const size_t dot = f.rfind('.');
            const std::string name = f.substr(5, dot - 5), g = f.substr(dot + 1);
            const edit::PlaceType* t = typeByName(ctx, {{"name", name}});
            if (!t) return nlohmann::json();
            const std::string unit = ctx.host->world->currentUnit().data.name;
            if (g == "objectId") return t->objectId;
            if (g == "category") return edit::categoryName(t->category);
            if (g == "total") return t->total;
            if (g == "units") return t->units.size();
            if (g == "here") return t->units.contains(unit) ? t->units.at(unit) : 0u;
            if (g == "runtime") return t->runtime;
            if (g == "links") return t->links;
            if (g == "withData") return t->withData;
            if (g == "withScript") return t->withScript;
            if (g == "mode") {
                const auto h = edit::placeHow(*t, unit);
                return h.mode == edit::PlaceHow::Mode::Copy ? "copy" : h.mode == edit::PlaceHow::Mode::Blank ? "blank" : "none";
            }
            return std::nullopt;
        }
        return std::nullopt;
    }
    if (n == "trigger.handles") return level(ctx).handleLines;
    if (n.starts_with("trigger.events.") || n.starts_with("trigger.entered.")) { // event kinds the runtime log holds for that uid; entered: an Enter among them
        const bool entered = n.starts_with("trigger.entered.");
        const int32_t uid = uidArg(ctx, n.substr(entered ? 16 : 15));
        nlohmann::json out = nlohmann::json::array();
        for (const auto& e : ctx.runtime.events())
            if (e.source == uid) out.push_back(script::eventName(e.kind));
        if (entered) return std::ranges::find(out, nlohmann::json("enter")) != out.end();
        return out;
    }
    if (n.starts_with("trigger.inside.")) {
        const script::Object* o = ctx.host->world->script().find(uidArg(ctx, n.substr(15)));
        return o ? nlohmann::json(o->inside) : nlohmann::json();
    }
    if (n.starts_with("trigger.live.")) { // the runtime object's shape: kind/half/radius (script::Runtime)
        const std::string f = n.substr(13);
        const size_t dot = f.find('.');
        const script::Object* o = ctx.host->world->script().find(uidArg(ctx, f.substr(0, dot)));
        if (!o) return nlohmann::json();
        const std::string g = dot == std::string::npos ? "" : f.substr(dot + 1);
        if (g == "kind") return int(o->shape.kind);
        if (g.starts_with("half/")) return o->shape.half[std::stoi(g.substr(5)) % 3];
        if (g == "radius") return o->shape.radius;
        return true;
    }
    if (n.starts_with("trigger.")) { // the primary's: plane, type, half/N, radius, oneSided, overridden, original
        const edit::Key* k = ctx.selection.primary();
        const auto row = k ? triggerRow(ctx, *k) : std::nullopt;
        if (!row) return nlohmann::json();
        const std::string f = n.substr(8);
        if (f == "plane") return row->plane;
        if (f == "type") return row->shape.type;
        if (f.starts_with("half/")) return row->shape.half[std::stoi(f.substr(5)) % 3];
        if (f == "radius") return row->shape.radius;
        if (f == "oneSided") return row->shape.oneSided;
        if (f == "overridden") return row->overridden;
        if (f == "original") return row->original.has_value();
        return std::nullopt;
    }
    if (n.starts_with("level.enemy.")) { // an enemy with that intro uid runs in the World
        const int32_t uid = uidArg(ctx, n.substr(12));
        return std::ranges::any_of(ctx.host->world->enemies().all(), [&](const auto& e) { return e->uid() == uid; });
    }
    if (n.starts_with("level.object.")) // a script object with that intro uid runs in the World
        return ctx.host->world->script().find(uidArg(ctx, n.substr(13))) != nullptr;
    if (n.starts_with("level.meshes.")) { // render meshes the instance index links to intro uid
        ctx.refreshInstances();
        const auto k = ctx.instances.keyForUid(uidArg(ctx, n.substr(13)));
        const edit::Instance* in = k ? ctx.instances.find(*k) : nullptr;
        return in ? nlohmann::json(in->meshes.size()) : nlohmann::json();
    }
    if (n.starts_with("savedTrigger:")) { // savedTrigger:<unit>:<uid>:<pointer below values> (formats::loadOverrides)
        if (!ctx.project) return nlohmann::json();
        const std::string rest = n.substr(13);
        const size_t a = rest.find(':'), b = rest.find(':', a + 1);
        const auto all = formats::loadOverrides(ctx.project->dir() / "levels");
        const auto u = all.find(rest.substr(0, a));
        if (u == all.end()) return nlohmann::json();
        const auto t = u->second.triggers.find(uidArg(ctx, rest.substr(a + 1, b - a - 1)));
        if (t == u->second.triggers.end()) return nlohmann::json();
        const nlohmann::json j = shapeJson(t->second.values);
        const nlohmann::json::json_pointer p("/" + rest.substr(b + 1));
        return nlohmann::json(j.contains(p) ? j.at(p) : nlohmann::json());
    }
    return std::nullopt;
}

const TestModuleRegistration kLevelToolTests{{.name = "level-tools",
                                              .order = 700,
                                              .steps = {"palette-wait", "palette-place", "palette-arm", "set-trigger", "trigger-handle"},
                                              .step = levelTestStep,
                                              .probe = levelTestProbe}};

} // namespace ou::editor
