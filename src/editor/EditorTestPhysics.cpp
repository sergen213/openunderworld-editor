// Editor-test steps and probes for the Physics panel, query tool and overlays (EditorTest.hpp lists them): they act
// through the same functions the panel and viewport use (Physics.hpp).
#include <algorithm>
#include <optional>
#include <string>
#include <tuple>

#include "collision/CollisionDebug.hpp"
#include "editor/EditorContext.hpp"
#include "editor/Physics.hpp"
#include "editor/RenderSettings.hpp"
#include "formats/Overrides.hpp"
#include "game/Game.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

std::optional<std::pair<std::string, uint32_t>> picked; // the last terrain-group step's (unit, model): terrain.picked.*

std::optional<BodyRow> inspected(EditorContext& ctx) {
    const auto& st = ctx.render.physics;
    if (!st.body) return std::nullopt;
    for (auto& r : physicsBodies(ctx))
        if (r.d.kind == st.body->first && r.d.key == st.body->second) return r;
    return std::nullopt;
}

} // namespace

static std::optional<std::string> physicsTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    auto& st = ctx.render.physics;
    if (d == "physics-overlays") { // Show menu > Physics flags by preference key
        for (const auto& [k, v] : s.items()) {
            if (k == "do") continue;
            if (k == "all") {
                for (const char* f : {"shapes", "constraints", "contacts", "velocities", "bounds", "centres", "lara", "cameras"}) *physicsToggle(ctx, f) = v.get<bool>();
                continue;
            }
            bool* f = physicsToggle(ctx, k);
            if (!f) return "no physics overlay " + k;
            *f = v.get<bool>();
        }
        savePhysicsView(ctx);
        return std::string();
    }
    if (d == "physics-query") {
        if (s.contains("radius")) st.radius = s["radius"].get<float>();
        if (s.contains("height")) st.height = s["height"].get<float>();
        if (s.contains("mask")) {
            const std::string m = s["mask"];
            st.mask = m == "camera" ? collision::kCameraMask : m == "sight" ? collision::kSightMask : m == "terrain" ? collision::kTerrainMask
                                                                                                    : collision::kSolidMask;
        }
        const std::string t = s.value("tool", std::string(physicsQueryName(st.query)));
        static constexpr PhysicsQuery kAll[] = {PhysicsQuery::Off, PhysicsQuery::Ray, PhysicsQuery::SphereSweep, PhysicsQuery::CapsuleSweep,
                                                PhysicsQuery::Overlap, PhysicsQuery::GroundProbe};
        const auto q = std::ranges::find(kAll, t, [](PhysicsQuery x) { return std::string(physicsQueryName(x)); });
        if (q == std::end(kAll)) return "unknown query tool " + t;
        st.query = *q;
        if (!s.contains("at")) return std::string();
        const auto& v = ctx.viewportRect; // a click there, as ViewportPanel's
        const glm::vec2 at{v[0] + v[2] * s["at"][0].get<float>(), v[1] + v[3] * s["at"][1].get<float>()};
        if (!physicsQueryClick(ctx, at)) return std::string("the query tool is off: a click selects");
        if (!st.last) return std::string("no view ray at that point");
        std::printf("ou-editor-test: %s\n", describe(*st.last).c_str());
        return std::string();
    }
    if (d == "select-body") { // {"index": n} among the bodies (of "kind" if given), as the panel's list
        const auto rows = physicsBodies(ctx);
        const std::string kind = s.value("kind", std::string());
        size_t n = s.value("index", size_t(0));
        for (const auto& r : rows) {
            if (!kind.empty() && physics::Scene::debugKindName(r.d.kind) != kind) continue;
            if (n--) continue;
            st.body = {r.d.kind, r.d.key};
            if (r.key) ctx.selection.select(*r.key);
            return std::string();
        }
        return "no body " + std::to_string(s.value("index", 0)) + (kind.empty() ? "" : " of kind " + kind) + " (" + std::to_string(rows.size()) + " bodies)";
    }
    if (d == "terrain-group") { // {"model": m | "pick": "hit", "unit": u (default: the hit's / current), "enabled": bool | null}
        std::string unit = s.value("unit", ctx.host->world->currentUnit().data.name);
        if (s.contains("aim")) { // {"aim": n}: the camera looks at the largest face of the n-th toggleable group of `unit`
            for (const auto& u : ctx.host->world->units()) {
                if (u.data.name != unit) continue;
                const auto& c = u.data.col;
                for (uint32_t g = 0, n = s["aim"].get<uint32_t>(); g < c.terrainGroupCount(); ++g) {
                    if (!c.terrainGroupModel(g)) continue;
                    float best = 0;
                    glm::vec3 at{0}, normal{0};
                    for (const auto& f : c.faces) {
                        if (f.group != g) continue;
                        const glm::vec3 a = c.vertices[f.v[0]], b = c.vertices[f.v[1]], e = c.vertices[f.v[2]];
                        const glm::vec3 x = glm::cross(b - a, e - a);
                        if (const float area = glm::length(x); area > best) best = area, at = (a + b + e) / 3.0f + u.offset, normal = x / area;
                    }
                    if (best == 0 || n--) continue;
                    ctx.camera.lookAt(at + normal * s.value("distance", 600.0f), at);
                    return std::string();
                }
            }
            return "no toggleable terrain group " + std::to_string(s["aim"].get<int>()) + " in " + unit;
        }
        uint32_t model = 0;
        const std::string pick = s.value("pick", std::string());
        if (pick == "hit") {
            if (!st.last || !st.last->hit || !st.last->model) return std::string("the last query met no terrain group with a model index");
            unit = st.last->unit, model = *st.last->model;
        } else if (pick == "picked") {
            if (!picked) return std::string("no terrain group picked yet");
            std::tie(unit, model) = *picked;
        } else {
            model = s["model"].get<uint32_t>();
        }
        picked = {unit, model};
        if (const auto e = setTerrainGroup(ctx, unit, model, s["enabled"]); !e.empty()) return e;
        return std::string();
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> physicsTestProbe(EditorContext& ctx, const std::string& n) {
    const auto& st = ctx.render.physics;
    const auto& w = *ctx.host->world;
    const auto& scene = w.physics();
    if (n == "physics.bodies") return scene.bodyCount();
    if (n == "physics.awake") return scene.activeBodyCount();
    if (n == "physics.rows") return scene.debugInfo().size();
    if (n == "physics.asleep") {
        const auto b = scene.debugInfo();
        return std::ranges::count_if(b, [](const auto& x) { return x.asleep; });
    }
    if (n.starts_with("physics.kinds.")) {
        const auto b = scene.debugInfo();
        return std::ranges::count_if(b, [&](const auto& x) { return physics::Scene::debugKindName(x.kind) == n.substr(14); });
    }
    if (n == "physics.layers") return scene.layerTable().size();
    if (n == "physics.lines") return st.lines;
    if (n == "physics.contacts") return scene.contacts().size();
    if (n == "physics.recorded") return st.contacts;
    if (n == "physics.stepMs") return st.stepMs;
    if (n.starts_with("body.")) {
        const auto r = inspected(ctx);
        if (!r) return nlohmann::json();
        const std::string f = n.substr(5);
        if (f == "kind") return std::string(physics::Scene::debugKindName(r->d.kind));
        if (f == "uid") return r->uid;
        if (f == "object") return r->object;
        if (f == "mass") return r->d.mass;
        if (f == "asleep") return r->d.asleep;
        if (f == "speed") return glm::length(r->d.vel);
        const physics::ObjectPhysics* o = r->object.empty() ? nullptr : objectPhysics(ctx, r->object);
        if (f == "prims") return o ? int(o->prims.size()) : -1;
        if (f == "dataMass") return o ? physics::massProps(*o).mass : -1.0f;
        return std::nullopt;
    }
    if (n.starts_with("query.")) {
        if (!st.last) return nlohmann::json();
        const auto& q = *st.last;
        const std::string f = n.substr(6);
        if (f == "hit") return q.hit.has_value();
        if (f == "overlaps") return q.overlaps.size();
        if (f == "picked") return q.hit && q.model && picked && picked->first == q.unit && picked->second == *q.model; // the terrain-group step's
        if (!q.hit) return nlohmann::json();
        if (f == "x") return q.hit->point.x;
        if (f == "y") return q.hit->point.y;
        if (f == "z") return q.hit->point.z;
        if (f == "nz") return q.hit->normal.z;
        if (f == "unit") return q.unit;
        if (f == "group") return q.group;
        if (f == "model") return q.model ? nlohmann::json(*q.model) : nlohmann::json();
        if (f == "owner") return q.owner;
        if (f == "material") return q.material;
        if (f == "mask") return q.mask;
        if (f == "jolt") return q.jolt ? nlohmann::json(glm::distance(*q.jolt, q.hit->point)) : nlohmann::json();
        return std::nullopt;
    }
    if (n == "terrain.disabledLines") { // Show > Collision's red lines (disabled terrain groups) within its radius now
        std::vector<collision::DebugLine> lines;
        collision::terrainLines(w.collision(), lines, {ctx.viewCamera.position, ctx.render.overlayRadius});
        return std::ranges::count(lines, collision::debug_color::kDisabled, &collision::DebugLine::color);
    }
    if (n == "terrain.groups" || n == "terrain.disabled") {
        const auto g = terrainGroups(ctx);
        return n == "terrain.groups" ? g.size() : size_t(std::ranges::count_if(g, [](const auto& r) { return !r.enabled; }));
    }
    if (n.starts_with("terrain.enabled.") || n.starts_with("terrain.saved.") || n.starts_with("terrain.picked.")) { // .<unit>.<model>
        std::string unit;
        uint32_t model = 0;
        bool saved = n.starts_with("terrain.saved.");
        if (n.starts_with("terrain.picked.")) { // .enabled | .saved: the last terrain-group step's group
            if (!picked) return nlohmann::json();
            std::tie(unit, model) = *picked;
            saved = n == "terrain.picked.saved";
        } else {
            const std::string rest = n.substr(saved ? 14 : 16);
            const size_t dot = rest.rfind('.');
            if (dot == std::string::npos) return std::nullopt;
            unit = rest.substr(0, dot), model = uint32_t(std::stoul(rest.substr(dot + 1)));
        }
        if (saved) {
            if (!ctx.project) return nlohmann::json();
            const auto all = formats::loadOverrides(ctx.project->dir() / "levels");
            const auto u = all.find(unit);
            if (u == all.end()) return nlohmann::json();
            const auto g = u->second.terrainGroups.find(model);
            return g == u->second.terrainGroups.end() ? nlohmann::json() : nlohmann::json(g->second);
        }
        for (const auto& r : terrainGroups(ctx))
            if (r.unit == unit && r.model == model) return r.enabled;
        return nlohmann::json();
    }
    return std::nullopt;
}

const TestModuleRegistration kPhysicsTests{{.name = "physics",
                                            .order = 600,
                                            .steps = {"physics-overlays", "physics-query", "select-body", "terrain-group"},
                                            .step = physicsTestStep,
                                            .probe = physicsTestProbe}};

} // namespace ou::editor
