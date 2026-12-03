// Viewport editing (docs/ARCHITECTURE.md §5 "Viewport"): picking, box select, the transform drags the gizmo and the
// editor tests share, surface snapping, framing, camera bookmarks, overlay and selection lines.
#include <algorithm>
#include <cmath>
#include <cstring>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/Organize.hpp"

namespace ou::editor {
namespace {

// RGBA8, little-endian (render::DebugLine)
constexpr uint32_t kPrimary = 0xFF20A0FFu, kSecondary = 0xFFFFE0A0u, kMarker = 0xFFFFDC00u, kLight = 0xFF3CDCFFu,
                   kWater = 0xFFFF8C3Cu, kPortal = 0xFFFF3CFFu;

void line(std::vector<render::DebugLine>& out, glm::vec3 a, glm::vec3 b, uint32_t c) { out.push_back({{a.x, a.y, a.z}, {b.x, b.y, b.z}, c}); }
void cross(std::vector<render::DebugLine>& out, glm::vec3 p, float r, uint32_t c) {
    for (int a = 0; a < 3; ++a) {
        glm::vec3 d(0);
        d[a] = r;
        line(out, p - d, p + d, c);
    }
}
// The 12 edges of box {lo, hi} under `m`.
void box(std::vector<render::DebugLine>& out, glm::vec3 lo, glm::vec3 hi, const glm::mat4& m, uint32_t c) {
    glm::vec3 p[8];
    for (int i = 0; i < 8; ++i) p[i] = glm::vec3(m * glm::vec4(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z, 1));
    for (int i = 0; i < 8; ++i)
        for (int b = 1; b < 8; b <<= 1)
            if (!(i & b)) line(out, p[i], p[i | b], c);
}
void circle(std::vector<render::DebugLine>& out, glm::vec3 c, float r, int axis, uint32_t col) {
    constexpr int n = 32;
    for (int i = 0; i < n; ++i) {
        const float a0 = 6.2831853f * float(i) / n, a1 = 6.2831853f * float(i + 1) / n;
        glm::vec3 p0(0), p1(0);
        p0[(axis + 1) % 3] = std::cos(a0) * r, p0[(axis + 2) % 3] = std::sin(a0) * r;
        p1[(axis + 1) % 3] = std::cos(a1) * r, p1[(axis + 2) % 3] = std::sin(a1) * r;
        line(out, c + p0, c + p1, col);
    }
}
glm::mat4 noScale(glm::mat4 m) {
    for (int c = 0; c < 3; ++c) m[c] = glm::vec4(glm::normalize(glm::vec3(m[c])), 0);
    return m;
}

} // namespace

// ------------------------------------------------------------------------------------------------------- settings

void EditorContext::loadViewSettings() {
    auto& v = view;
    v.tool = Tool(std::clamp(prefs.get("/viewport/tool", int(v.tool)), 0, 3));
    v.local = prefs.get("/viewport/local", v.local);
    v.snapGrid = prefs.get("/viewport/snapGrid", v.snapGrid), v.grid = prefs.get("/viewport/grid", v.grid);
    v.snapAngle = prefs.get("/viewport/snapAngle", v.snapAngle), v.angle = prefs.get("/viewport/angle", v.angle);
    v.snapScale = prefs.get("/viewport/snapScale", v.snapScale), v.scaleStep = prefs.get("/viewport/scaleStep", v.scaleStep);
    v.surface = prefs.get("/viewport/surface", v.surface), v.alignNormal = prefs.get("/viewport/alignNormal", v.alignNormal);
    v.showMarkers = prefs.get("/viewport/showMarkers", v.showMarkers), v.showTriggers = prefs.get("/viewport/showTriggers", v.showTriggers);
    v.showLights = prefs.get("/viewport/showLights", v.showLights), v.showWater = prefs.get("/viewport/showWater", v.showWater);
    v.showPortals = prefs.get("/viewport/showPortals", v.showPortals);
}

void EditorContext::saveViewSettings() {
    const auto& v = view;
    prefs.set("/viewport/tool", int(v.tool)), prefs.set("/viewport/local", v.local);
    prefs.set("/viewport/snapGrid", v.snapGrid), prefs.set("/viewport/grid", v.grid);
    prefs.set("/viewport/snapAngle", v.snapAngle), prefs.set("/viewport/angle", v.angle);
    prefs.set("/viewport/snapScale", v.snapScale), prefs.set("/viewport/scaleStep", v.scaleStep);
    prefs.set("/viewport/surface", v.surface), prefs.set("/viewport/alignNormal", v.alignNormal);
    prefs.set("/viewport/showMarkers", v.showMarkers), prefs.set("/viewport/showTriggers", v.showTriggers);
    prefs.set("/viewport/showLights", v.showLights), prefs.set("/viewport/showWater", v.showWater);
    prefs.set("/viewport/showPortals", v.showPortals);
}

// -------------------------------------------------------------------------------------------------------- picking

std::optional<edit::Ray> EditorContext::rayAt(glm::vec2 logical) const {
    if (!sceneRect) return std::nullopt;
    const ImVec2 s = ImGui::GetIO().DisplayFramebufferScale;
    return edit::screenRay(viewCamera, *sceneRect, logical * glm::vec2(s.x, s.y));
}

std::optional<glm::vec2> EditorContext::toScreen(glm::vec3 world) const {
    if (!sceneRect || sceneRect->width <= 0 || sceneRect->height <= 0) return std::nullopt;
    render::Camera c = viewCamera;
    c.jitter = glm::vec2(0), c.clipPlane = glm::vec4(0);
    const glm::vec4 clip = c.projection(float(sceneRect->width) / float(sceneRect->height)) * c.view() * glm::vec4(world, 1);
    if (clip.w <= 1e-3f) return std::nullopt;
    const glm::vec2 ndc = glm::vec2(clip) / clip.w;
    const ImVec2 s = ImGui::GetIO().DisplayFramebufferScale;
    return glm::vec2(sceneRect->x + (ndc.x + 1) * 0.5f * float(sceneRect->width), sceneRect->y + (1 - ndc.y) * 0.5f * float(sceneRect->height)) /
           glm::vec2(s.x, s.y);
}

namespace {
// An intro whose placement the project changed: its meshes were moved by setMeshTransform, the scene's own matrices
// (the decode's) are stale; its world matrix is where they are now.
bool moved(const EditorContext& c, const edit::Instance& in) {
    if (!c.project || in.key.kind != edit::Kind::Intro || in.meshes.empty()) return false;
    const auto* doc = c.project->find(in.key.unit);
    const std::string id = std::to_string(in.key.id);
    return doc && (!doc->get("intros", id).is_null() || !doc->get("added", id).is_null());
}
// Where an instance's index bounds are drawn: carried to where its meshes are now (a moved intro: the index measured them
// where the scene decode put them).
glm::mat4 boxMatrix(const EditorContext& c, const edit::Instance& in) {
    return moved(c, in) && !in.collider ? in.world * glm::inverse(glm::make_mat4(c.host->scene->meshes[in.meshes[0]].transform)) : glm::mat4(1);
}
} // namespace

std::optional<edit::PickHit> EditorContext::pickRay(const edit::Ray& ray, bool meshes, const std::set<int32_t>& skip) const {
    const auto& col = host->world->collision();
    constexpr float kMax = 1e6f;
    std::optional<edit::PickHit> best;
    float travelled = 0;
    for (int i = 0; i < 16 && travelled < kMax; ++i) { // through skipped colliders
        const auto h = col.raycast(ray.origin + ray.dir * travelled, ray.dir, kMax - travelled);
        if (!h) break;
        const int32_t uid = h->dynamic >= 0 ? col.dynamics[size_t(h->dynamic)].id : 0;
        if (h->dynamic >= 0 && skip.contains(uid)) {
            travelled += h->t + 1;
            continue;
        }
        edit::PickHit p;
        p.t = travelled + h->t, p.point = h->point, p.normal = h->normal;
        if (h->dynamic >= 0) p.source = edit::PickHit::Source::Collider, p.uid = uid;
        best = p;
        break;
    }
    if (meshes && host->scene) {
        // meshes not to meet where the scene has them: editor-hidden or skipped instances (left out), moved ones (met where
        // they are now, below)
        std::set<size_t> out;
        std::vector<std::pair<size_t, glm::mat4>> now;
        for (const auto& in : instances.all()) {
            const nlohmann::json m = meta(in.key);
            const bool hidden = m.value("hidden", false) || hiddenByLayer(*this, m) || (in.key.kind == edit::Kind::Intro && skip.contains(int32_t(in.key.id)));
            if (hidden) out.insert(in.meshes.begin(), in.meshes.end());
            else if (moved(*this, in))
                for (const size_t m : in.meshes) out.insert(m), now.push_back({m, in.world});
        }
        // a mesh lying on its own terrain collision (an IMF, the level geometry) is what was clicked: the mesh wins a near tie
        constexpr float kTie = 10;
        const auto better = [&](const std::optional<edit::PickHit>& m) {
            return m && (!best || m->t < best->t || (best->source == edit::PickHit::Source::Terrain && m->t < best->t + kTie));
        };
        const float limit = best ? best->t + (best->source == edit::PickHit::Source::Terrain ? kTie : 0) : kMax;
        const scene::SceneData& scene = *host->scene;
        if (auto m = edit::pickMeshes(scene, ray, limit, [&](size_t i) { return !out.contains(i); }); better(m)) best = m;
        if (!now.empty()) {
            scene::SceneData copies; // shortcut: copies the moved meshes per pick; a click, not a frame, pays it
            for (const auto& [m, world] : now) {
                copies.meshes.push_back(scene.meshes[m]);
                std::memcpy(copies.meshes.back().transform, glm::value_ptr(world), sizeof(float) * 16);
            }
            if (auto m = edit::pickMeshes(copies, ray, limit); better(m)) {
                m->mesh = now[*m->mesh].first;
                best = m;
            }
        }
    }
    if (!best) return best;
    if (best->mesh) best->key = instances.keyForMesh(*best->mesh);
    if (!best->key && best->uid) best->key = instances.keyForUid(best->uid);
    return best;
}

std::optional<edit::Key> EditorContext::clickSelect(glm::vec2 logical, int mod) {
    const auto ray = rayAt(logical);
    if (!ray) return std::nullopt;
    const auto hit = pickRay(*ray);
    if (!hit || !hit->key) {
        if (mod == 0) selection.clear();
        return std::nullopt;
    }
    if (mod == 0) selection.select(*hit->key);
    else if (mod == 1) selection.add(*hit->key);
    else selection.toggle(*hit->key);
    return hit->key;
}

size_t EditorContext::boxSelect(glm::vec2 a, glm::vec2 b, bool add) {
    const glm::vec2 lo = glm::min(a, b), hi = glm::max(a, b);
    std::vector<edit::Key> in;
    for (const auto& i : instances.all()) {
        if (i.key.kind == edit::Kind::Portal || meta(i.key).value("hidden", false) || hiddenByLayer(*this, meta(i.key))) continue;
        const auto p = toScreen(glm::vec3(i.world[3]));
        if (p && p->x >= lo.x && p->y >= lo.y && p->x <= hi.x && p->y <= hi.y) in.push_back(i.key);
    }
    if (!add) selection.clear();
    for (const auto& k : in) selection.add(k);
    return in.size();
}

// ----------------------------------------------------------------------------------------------------- transforms

namespace {
glm::vec3 unitOffset(const game::World& w, const std::string& unit) {
    for (const auto& u : w.units())
        if (u.data.name == unit) return u.offset;
    return glm::vec3(0);
}
} // namespace

std::optional<glm::mat4> EditorContext::gizmoMatrix() const {
    if (!edits) return std::nullopt;
    std::vector<glm::mat4> worlds;
    glm::mat4 primary{1};
    for (const auto& k : selection.keys()) {
        if (k.kind == edit::Kind::Portal) continue;
        const auto t = edits->transform(k);
        if (!t) continue;
        primary = glm::translate(glm::mat4(1), unitOffset(*host->world, k.unit)) * edit::toMatrix(*t);
        worlds.push_back(primary);
    }
    if (worlds.empty()) return std::nullopt;
    if (worlds.size() == 1) return view.local ? primary : glm::translate(glm::mat4(1), glm::vec3(primary[3]));
    glm::vec3 c(0);
    for (const auto& w : worlds) c += glm::vec3(w[3]);
    c /= float(worlds.size());
    glm::mat4 m = view.local ? noScale(primary) : glm::mat4(1);
    m[3] = glm::vec4(c, 1);
    return m;
}

std::string EditorContext::beginTransform(const glm::mat4& pivot) {
    if (auto why = editBlocked(); !why.empty()) return why;
    TransformDrag d;
    for (const auto& k : selection.keys()) {
        if (k.kind == edit::Kind::Portal) continue;
        const auto t = edits->transform(k);
        if (!t) continue;
        const glm::vec3 off = unitOffset(*host->world, k.unit);
        d.keys.push_back(k), d.offset.push_back(off), d.world.push_back(glm::translate(glm::mat4(1), off) * edit::toMatrix(*t));
        const edit::Instance* in = instances.find(k);
        d.box.push_back(in ? boxMatrix(*this, *in) : glm::mat4(1));
    }
    if (d.keys.empty()) return "nothing transformable selected";
    static uint64_t drags = 0;
    d.pivot = pivot, d.mergeKey = (uint64_t(0x6A) << 56) | ++drags;
    transformDrag = std::move(d);
    transformTotal = glm::mat4(1);
    dragActive = true;
    return "";
}

edit::Result EditorContext::updateTransform(const glm::mat4& total) {
    if (!transformDrag) return {false, "no transform open"};
    const TransformDrag& d = *transformDrag;
    std::vector<edit::Transform> ts;
    for (size_t i = 0; i < d.keys.size(); ++i)
        ts.push_back(edit::fromMatrix(glm::translate(glm::mat4(1), -d.offset[i]) * total * d.world[i]));
    auto r = edits->setTransform(d.keys, ts, d.mergeKey);
    if (r.ok) transformTotal = total;
    return r;
}

void EditorContext::endTransform() {
    transformDrag.reset(); // settle() closes the merged transaction (dragActive) on its next run
    transformTotal = glm::mat4(1);
}

std::optional<glm::mat4> EditorContext::surfaceTotal(glm::vec2 logical) const {
    const auto ray = rayAt(logical);
    const auto pivot = transformDrag ? std::optional(transformDrag->pivot) : gizmoMatrix();
    if (!ray || !pivot) return std::nullopt;
    std::set<int32_t> skip;
    for (const auto& k : transformDrag ? transformDrag->keys : selection.keys())
        if (k.kind == edit::Kind::Intro) skip.insert(int32_t(k.id));
    const auto hit = pickRay(*ray, true, skip);
    if (!hit) return std::nullopt;
    glm::mat4 r(1);
    if (view.alignNormal) { // up (+Z) turned onto the normal
        const glm::vec3 n = glm::normalize(hit->normal), axis = glm::cross(glm::vec3(0, 0, 1), n);
        if (glm::length(axis) > 1e-4f) r = glm::rotate(glm::mat4(1), std::acos(std::clamp(n.z, -1.0f, 1.0f)), glm::normalize(axis));
        else if (n.z < 0) r = glm::rotate(glm::mat4(1), 3.14159265f, glm::vec3(1, 0, 0));
    }
    return glm::translate(glm::mat4(1), hit->point) * r * glm::translate(glm::mat4(1), -glm::vec3((*pivot)[3]));
}

edit::Result EditorContext::dropToSurface() {
    if (auto why = editBlocked(); !why.empty()) return {false, why};
    std::vector<edit::Key> keys;
    std::vector<edit::Transform> ts;
    for (const auto& k : selection.keys()) {
        auto t = edits->transform(k);
        if (!t || k.kind == edit::Kind::Portal) continue;
        const glm::vec3 p = t->position + unitOffset(*host->world, k.unit);
        std::set<int32_t> skip;
        if (k.kind == edit::Kind::Intro) skip.insert(int32_t(k.id));
        const auto hit = pickRay({p + glm::vec3(0, 0, 50), {0, 0, -1}}, false, skip); // from just above: a slightly sunk origin
        if (!hit) continue;
        t->position.z += hit->point.z - p.z;
        keys.push_back(k), ts.push_back(*t);
    }
    if (keys.empty()) return {false, "no surface below the selection"};
    return edits->setTransform(keys, ts);
}

// ----------------------------------------------------------------------------------------------- camera, bookmarks

void EditorContext::frameAll() {
    const std::string& unit = host->world->currentUnit().data.name;
    std::array<std::vector<float>, 3> axes;
    for (const auto& in : instances.all())
        if (in.key.unit == unit && in.key.kind != edit::Kind::Portal)
            for (int a = 0; a < 3; ++a) axes[a].push_back(in.world[3][a]);
    if (axes[0].empty()) return;
    glm::vec3 lo, hi; // 2nd to 98th percentile: a stray far-off marker does not shrink the level to a dot
    for (int a = 0; a < 3; ++a) {
        auto& v = axes[a];
        std::ranges::sort(v);
        lo[a] = v[v.size() * 2 / 100], hi[a] = v[(v.size() - 1) * 98 / 100];
    }
    const glm::vec3 c = (lo + hi) * 0.5f;
    const float r = std::max(200.0f, glm::length(hi - lo) * 0.5f);
    camera.lookAt(c - camera.forward() * (r / std::tan(glm::radians(camera.fovDeg) * 0.5f)), c);
}

std::string EditorContext::storeBookmark(int n) {
    if (!project) return "bookmarks are saved in the project: open one first";
    const std::string& unit = host->world->currentUnit().data.name;
    project->settings()["bookmarks"][unit][std::to_string(n)] = {camera.position.x, camera.position.y, camera.position.z, camera.yaw, camera.pitch};
    settingsDirty = true;
    notify.status("Bookmark " + std::to_string(n) + " stored (" + unit + ")");
    return "";
}

std::string EditorContext::recallBookmark(int n) {
    if (!project) return "bookmarks are saved in the project: open one first";
    const std::string& unit = host->world->currentUnit().data.name;
    const auto& s = project->settings();
    const auto b = s.contains("bookmarks") && s["bookmarks"].contains(unit) ? s["bookmarks"][unit].value(std::to_string(n), nlohmann::json()) : nlohmann::json();
    if (!b.is_array() || b.size() != 5) return "no bookmark " + std::to_string(n) + " in " + unit + " (Ctrl+" + std::to_string(n) + " stores one)";
    camera.position = {b[0].get<float>(), b[1].get<float>(), b[2].get<float>()}, camera.yaw = b[3].get<float>(), camera.pitch = b[4].get<float>();
    return "";
}

// ---------------------------------------------------------------------------------------------------------- lines

void EditorContext::overlayLines(std::vector<render::DebugLine>& out) const {
    if (view.showTriggers)
        for (const auto& [ab, c] : host->world->script().debugLines()) line(out, ab.first, ab.second, c);
    if (view.showMarkers || view.showLights || view.showWater || view.showPortals)
        for (const auto& in : instances.all()) {
            const glm::vec3 p(in.world[3]);
            if (view.showMarkers && in.category == edit::Category::Marker) cross(out, p, 40, kMarker);
            if (view.showLights && in.category == edit::Category::Light) {
                cross(out, p, 30, kLight);
                if (in.bounds) // the light's range: its index bounds are the radius box
                    for (int a = 0; a < 3; ++a) circle(out, p, ((*in.bounds)[1].x - (*in.bounds)[0].x) * 0.5f, a, kLight);
            }
            if (in.bounds && ((view.showWater && in.category == edit::Category::Water) || (view.showPortals && in.category == edit::Category::Portal)))
                box(out, (*in.bounds)[0], (*in.bounds)[1], glm::mat4(1), in.category == edit::Category::Water ? kWater : kPortal);
        }
    for (const edit::Key& k : selection.keys()) {
        const uint32_t c = &k == selection.primary() ? kPrimary : kSecondary;
        const auto it = transformDrag ? std::ranges::find(transformDrag->keys, k) : std::vector<edit::Key>::const_iterator{};
        const bool dragged = transformDrag && it != transformDrag->keys.end();
        const edit::Instance* in = instances.find(k);
        if (in && in->bounds && in->category != edit::Category::Light) { // a drag moves the box it started with
            const glm::mat4 m = dragged ? transformTotal * transformDrag->box[size_t(it - transformDrag->keys.begin())] : boxMatrix(*this, *in);
            box(out, (*in->bounds)[0], (*in->bounds)[1], m, c);
        } else if (const auto p = position(k)) {
            cross(out, dragged ? glm::vec3(transformTotal * glm::vec4(*p, 1)) : *p, &k == selection.primary() ? 150.0f : 90.0f, c);
        }
    }
    out.insert(out.end(), panelLines.begin(), panelLines.end());
}

} // namespace ou::editor
