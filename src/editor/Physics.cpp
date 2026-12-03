#include "editor/Physics.hpp"

#include <algorithm>
#include <cstdio>

#include <imgui.h>

#include "cdc/Cdc.hpp"
#include "collision/CollisionDebug.hpp"
#include "editor/EditorContext.hpp"
#include "game/Game.hpp"
#include "game/WorldDebug.hpp"

namespace ou::editor {

namespace col = collision::debug_color;

const char* physicsQueryName(PhysicsQuery q) {
    switch (q) {
    case PhysicsQuery::Ray: return "ray";
    case PhysicsQuery::SphereSweep: return "sphere";
    case PhysicsQuery::CapsuleSweep: return "capsule";
    case PhysicsQuery::Overlap: return "overlap";
    case PhysicsQuery::GroundProbe: return "ground";
    default: return "off";
    }
}

// ---- bodies --------------------------------------------------------------------------------------------------------

std::vector<BodyRow> physicsBodies(EditorContext& ctx) {
    const auto& w = *ctx.host->world;
    std::vector<BodyRow> rows;
    for (auto& d : w.physics().debugInfo()) {
        BodyRow r{std::move(d)};
        r.uid = game::bodyOwner(r.d);
        if (r.uid) {
            r.key = ctx.instances.keyForUid(r.uid);
            if (const auto* o = w.script().find(r.uid)) r.object = o->name;
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

const physics::ObjectPhysics* objectPhysics(EditorContext& ctx, const std::string& name) {
    auto& cache = ctx.render.physics.objectPhysics;
    if (const auto it = cache.find(name); it != cache.end()) return it->second.get();
    std::shared_ptr<const physics::ObjectPhysics> p;
    try {
        if (ctx.host->bigfile)
            if (auto bytes = ctx.host->bigfile->read("pc-w\\" + name + ".drm"))
                p = std::make_shared<const physics::ObjectPhysics>(physics::loadObjectPhysics(cdc::parseDrm(std::move(*bytes))));
    } catch (const std::exception& e) { // a layout the decoder refuses: shown as none
        std::fprintf(stderr, "ou-editor: %s: object physics: %s\n", name.c_str(), e.what());
    }
    return cache.emplace(name, std::move(p)).first->second.get();
}

// ---- terrain groups ------------------------------------------------------------------------------------------------

std::vector<TerrainGroupRow> terrainGroups(EditorContext& ctx) {
    std::vector<TerrainGroupRow> rows;
    for (const auto& u : ctx.host->world->units()) {
        const auto& c = u.data.col;
        std::vector<size_t> faces(c.terrainGroupCount());
        for (const auto& f : c.faces)
            if (f.group < faces.size()) ++faces[f.group];
        const edit::Document* doc = ctx.project ? ctx.project->find(u.data.name) : nullptr;
        for (uint32_t g = 0; g < faces.size(); ++g) {
            TerrainGroupRow r{u.data.name, g, c.terrainGroupModel(g), c.terrainGroupIndexEnabled(g), faces[g], {}};
            if (doc && r.model)
                if (const auto v = doc->get("terrainGroups", std::to_string(*r.model)); v.is_boolean()) r.overridden = v.get<bool>();
            rows.push_back(std::move(r));
        }
    }
    return rows;
}

std::string setTerrainGroup(EditorContext& ctx, const std::string& unit, uint32_t model, nlohmann::json enabled) {
    if (auto why = ctx.editBlocked(); !why.empty()) return why;
    const auto r = ctx.edits->setTerrainGroup(unit, model, std::move(enabled));
    return r.ok ? std::string() : r.error;
}

// ---- queries -------------------------------------------------------------------------------------------------------

namespace {

// What the hit face belongs to: the merged mesh's terrain faces are the loaded units' in order
// (World::rebuildCollision -> CollisionMesh::appendPart), groups offset the same way.
void attribute(const game::World& w, QueryResult& r) {
    if (!r.hit) return;
    const auto& m = w.collision();
    if (r.hit->dynamic >= 0) {
        const auto& d = m.dynamics.at(size_t(r.hit->dynamic));
        r.owner = d.id;
        if (d.shape && r.hit->face < d.shape->faces.size()) {
            const auto& f = d.shape->faces[r.hit->face];
            r.material = f.material, r.mask = f.mask, r.flags = f.flags, r.clientFlags = f.clientFlags;
        }
        return;
    }
    if (r.hit->face >= m.faces.size()) return;
    const auto& f = m.faces[r.hit->face];
    r.material = f.material, r.mask = f.mask, r.flags = f.flags, r.clientFlags = f.clientFlags;
    size_t faces = 0, groups = 0;
    for (const auto& u : w.units()) {
        const auto& c = u.data.col;
        if (r.hit->face < faces + c.faces.size()) {
            r.unit = u.data.name;
            r.group = int(f.group) - int(groups);
            if (r.group >= 0) r.model = c.terrainGroupModel(uint32_t(r.group));
            return;
        }
        faces += c.faces.size(), groups += c.terrainGroupCount();
    }
}

} // namespace

std::optional<QueryResult> runPhysicsQuery(EditorContext& ctx, PhysicsQuery q, glm::vec2 logical) {
    if (q == PhysicsQuery::Off) return std::nullopt;
    const auto ray = ctx.rayAt(logical);
    if (!ray) return std::nullopt;
    const auto& w = *ctx.host->world;
    const auto& m = w.collision();
    const auto& st = ctx.render.physics;
    QueryResult r;
    r.query = q;
    r.from = ray->origin;
    const glm::vec3 delta = ray->dir * st.maxDistance;
    r.to = r.from + delta;
    const glm::vec3 up(0, 0, 1);
    switch (q) {
    case PhysicsQuery::Ray: {
        r.hit = m.raycast(r.from, ray->dir, st.maxDistance, st.mask);
        const physics::Scene::Segment seg{r.from, r.to};
        std::optional<physics::Scene::SegmentHit> j;
        w.physics().castSegments(std::span(&seg, 1), std::span(&j, 1), st.mask);
        if (j) r.jolt = j->point;
        break;
    }
    case PhysicsQuery::SphereSweep:
        r.hit = m.sweepSphere(r.from, st.radius, delta, st.mask);
        r.shapeAt = r.from + delta * (r.hit ? r.hit->t : 1.0f);
        break;
    case PhysicsQuery::CapsuleSweep: {
        const glm::vec3 axis = up * std::max(st.height - 2 * st.radius, 0.0f); // lower sphere centre at the camera
        r.hit = m.sweepCapsule(r.from, r.from + axis, st.radius, delta, st.mask);
        r.shapeAt = r.from + delta * (r.hit ? r.hit->t : 1.0f);
        break;
    }
    case PhysicsQuery::Overlap: { // an upright capsule standing where the ray meets the collision
        const auto at = m.raycast(r.from, ray->dir, st.maxDistance, st.mask);
        if (!at) return r;
        r.shapeAt = at->point, r.to = at->point;
        const glm::vec3 a = at->point + up * st.radius, b = at->point + up * std::max(st.height - st.radius, st.radius);
        r.overlaps = m.overlapCapsule(a, b, st.radius, st.mask);
        r.hit = at;
        break;
    }
    case PhysicsQuery::GroundProbe: { // straight down through the point under the cursor
        const auto at = m.raycast(r.from, ray->dir, st.maxDistance, st.mask);
        if (!at) return r;
        r.from = at->point + up * st.probeAbove, r.to = at->point - up * st.probeBelow;
        r.hit = m.groundProbe(r.from, st.probeAbove + st.probeBelow, st.mask);
        break;
    }
    default: break;
    }
    attribute(w, r);
    return r;
}

bool physicsQueryClick(EditorContext& ctx, glm::vec2 logical) {
    auto& st = ctx.render.physics;
    if (st.query == PhysicsQuery::Off) return false;
    st.last = runPhysicsQuery(ctx, st.query, logical);
    return true;
}

std::string describe(const QueryResult& r) {
    if (!r.hit) return std::string(physicsQueryName(r.query)) + ": no hit";
    char b[320];
    const auto& h = *r.hit;
    std::string what;
    if (r.owner) what = "object " + std::to_string(r.owner);
    else if (!r.unit.empty())
        what = r.unit + " group " + std::to_string(r.group) + (r.model ? " (model " + std::to_string(*r.model) + ")" : std::string());
    std::snprintf(b, sizeof b, "%s: %s at %.1f %.1f %.1f, normal %.2f %.2f %.2f, face %u material %u mask 0x%02X", physicsQueryName(r.query),
                  what.c_str(), h.point.x, h.point.y, h.point.z, h.normal.x, h.normal.y, h.normal.z, h.face, r.material, r.mask);
    std::string s = b;
    if (r.query == PhysicsQuery::Overlap) s += ", " + std::to_string(r.overlaps.size()) + " faces overlap";
    return s;
}

// ---- per frame -----------------------------------------------------------------------------------------------------

void physicsFrame(EditorContext& ctx) {
    auto& st = ctx.render.physics;
    auto& w = *ctx.host->world;
    w.recordPhysicsContacts(st.contacts); // a fresh World (Stop, reload) starts with it off
    const uint64_t ticks = w.ticks();
    if (ticks > st.lastTicks && st.lastTicks) st.stepMs = (w.tickTimes.physicsMs - st.lastPhysicsMs) / double(ticks - st.lastTicks);
    if (ticks != st.lastTicks) st.lastTicks = ticks, st.lastPhysicsMs = w.tickTimes.physicsMs;
    st.hover.reset();
    if (st.query != PhysicsQuery::Off && ctx.mode != Mode::Play && ctx.viewportHovered) {
        const ImVec2 p = ImGui::GetMousePos();
        st.hover = runPhysicsQuery(ctx, st.query, {p.x, p.y});
    }
}

namespace {

void queryLines(const QueryResult& r, const PhysicsViewState& st, std::vector<collision::DebugLine>& out, bool pinned) {
    const uint32_t path = pinned ? collision::rgba(0xFF, 0xFF, 0x60) : collision::rgba(0xFF, 0xFF, 0xFF, 0xA0);
    const uint32_t hit = collision::rgba(0x60, 0xFF, 0x60);
    const glm::vec3 up(0, 0, 1);
    switch (r.query) {
    case PhysicsQuery::Ray:
    case PhysicsQuery::GroundProbe:
        collision::probeLines(out, r.from, r.to, r.hit ? &*r.hit : nullptr, path, hit);
        if (r.jolt) collision::crossLines(out, *r.jolt, 10, collision::rgba(0xFF, 0x40, 0xFF));
        break;
    case PhysicsQuery::SphereSweep:
        out.push_back({r.from, r.shapeAt, path});
        collision::sphereLines(out, r.shapeAt, st.radius, r.hit ? hit : path);
        break;
    case PhysicsQuery::CapsuleSweep:
        out.push_back({r.from, r.shapeAt, path});
        collision::capsuleLines(out, r.shapeAt, r.shapeAt + up * std::max(st.height - 2 * st.radius, 0.0f), st.radius, r.hit ? hit : path);
        break;
    case PhysicsQuery::Overlap:
        if (!r.hit) break;
        collision::capsuleLines(out, r.shapeAt + up * st.radius, r.shapeAt + up * std::max(st.height - st.radius, st.radius), st.radius,
                                r.overlaps.empty() ? hit : collision::rgba(0xFF, 0x50, 0x40));
        for (const auto& h : r.overlaps) collision::crossLines(out, h.point, 8, collision::rgba(0xFF, 0x50, 0x40));
        break;
    default: break;
    }
    if (r.hit && r.query != PhysicsQuery::Ray && r.query != PhysicsQuery::GroundProbe)
        out.push_back({r.hit->point, r.hit->point + r.hit->normal * 60.0f, hit});
}

} // namespace

void physicsOverlayLines(EditorContext& ctx, std::vector<render::DebugLine>& out) {
    auto& st = ctx.render.physics;
    const auto& w = *ctx.host->world;
    std::vector<collision::DebugLine> lines;
    uint32_t draw = 0;
    using S = physics::Scene;
    if (st.shapes) draw |= S::kDrawShapes;
    if (st.constraints) draw |= S::kDrawConstraints;
    if (st.contacts) draw |= S::kDrawContacts;
    if (st.velocities) draw |= S::kDrawVelocities;
    if (st.bounds) draw |= S::kDrawBounds;
    if (st.centres) draw |= S::kDrawCentres;
    if (draw && st.sleeping) draw |= S::kDrawSleeping;
    const collision::DebugFilter f{ctx.viewCamera.position, ctx.render.overlayRadius};
    if (draw) {
        w.physics().debugLines(lines, draw);
        std::erase_if(lines, [&](const collision::DebugLine& l) { return !f.near(l.a) && !f.near(l.b); });
    }
    if (st.lara) game::laraDebugLines(w, lines);
    if (st.cameras) collision::cameraLines(w.collision(), lines, f);
    if (st.last) queryLines(*st.last, st, lines, true);
    if (st.hover) queryLines(*st.hover, st, lines, false);
    st.lines = lines.size();
    out.reserve(out.size() + lines.size());
    for (const auto& l : lines) out.push_back({{l.a.x, l.a.y, l.a.z}, {l.b.x, l.b.y, l.b.z}, l.color});
}

namespace {

struct Toggle {
    const char* key;
    const char* label;
    bool PhysicsViewState::* flag;
    const char* tip;
};
constexpr Toggle kToggles[] = {
    {"dynamics", "Moving solids", &PhysicsViewState::dynamics, "With Collision: the moving solids' triangles (doors, blocks, bodies) in orange."},
    {"shapes", "Jolt shapes", &PhysicsViewState::shapes,
     "Every Jolt body's shape, coloured by kind (Physics panel legend); bodies exist only while something can land."},
    {"constraints", "Constraints", &PhysicsViewState::constraints, "Each constraint's frame axes at both bodies, a line between them; vehicle wheels."},
    {"contacts", "Contacts", &PhysicsViewState::contacts, "Contact points and normals of the last step (recorded while on; read only)."},
    {"velocities", "Velocities", &PhysicsViewState::velocities, "Linear velocity (0.25 s of travel) and angular velocity of awake bodies."},
    {"bounds", "Bounds", &PhysicsViewState::bounds, "Each body's world AABB."},
    {"centres", "Centres of mass", &PhysicsViewState::centres, "A cross at each body's centre of mass."},
    {"sleeping", "Grey when asleep", &PhysicsViewState::sleeping, "Shapes of bodies the solver is not stepping drawn grey."},
    {"lara", "Lara capsule", &PhysicsViewState::lara, "Lara's collision capsule (white) and ground probe (cyan, hit green)."},
    {"cameras", "Camera records", &PhysicsViewState::cameras, "Camera markup records: splines and focus points."},
};

} // namespace

void physicsShowItems(EditorContext& ctx) {
    auto& st = ctx.render.physics;
    ImGui::SeparatorText("Physics");
    bool changed = false;
    for (const auto& t : kToggles) {
        changed |= ImGui::Checkbox(t.label, &(st.*t.flag));
        ImGui::SetItemTooltip("%s", t.tip);
    }
    if (changed) savePhysicsView(ctx);
}

void loadPhysicsView(EditorContext& ctx) {
    auto& st = ctx.render.physics;
    for (const auto& t : kToggles) st.*t.flag = ctx.prefs.get(std::string("/viewport/physics/") + t.key, st.*t.flag);
}

void savePhysicsView(EditorContext& ctx) {
    const auto& st = ctx.render.physics;
    for (const auto& t : kToggles) ctx.prefs.set(std::string("/viewport/physics/") + t.key, st.*t.flag);
}

bool* physicsToggle(EditorContext& ctx, std::string_view key) {
    for (const auto& t : kToggles)
        if (key == t.key) return &(ctx.render.physics.*t.flag);
    return nullptr;
}

} // namespace ou::editor
