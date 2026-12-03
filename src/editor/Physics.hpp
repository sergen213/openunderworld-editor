// Physics and collision (docs/physics.md): the World's Jolt scene as the engine's debug view reports it (bodies, layers,
// shape / constraint / contact lines; physics::Scene::debugInfo / debugLines), collision queries in the viewport (ray,
// sphere / capsule sweep, overlap, ground probe; collision::CollisionMesh and physics::Scene::castSegments, read only),
// the viewport's physics overlays, and the terrain group overrides (edit::Commands::setTerrainGroup: the unit re-enters,
// game::loadUnitData applies them).
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "collision/Collision.hpp"
#include "edit/Key.hpp"
#include "physics/Physics.hpp"
#include "render/Renderer.hpp"

namespace ou::editor {

struct EditorContext;

enum class PhysicsQuery : uint8_t { Off, Ray, SphereSweep, CapsuleSweep, Overlap, GroundProbe };
const char* physicsQueryName(PhysicsQuery q); // "ray", "sphere", "capsule", "overlap", "ground" ("off")

// What a query met (all positions world).
struct QueryResult {
    PhysicsQuery query = PhysicsQuery::Off;
    glm::vec3 from{0}, to{0};        // the ray / sweep path (ray: from the camera; overlap / ground: the probe segment)
    std::optional<collision::Hit> hit;
    glm::vec3 shapeAt{0};            // sweeps: the shape's centre (capsule: its lower end) at contact; overlap: the feet
    // What the hit face belongs to: a terrain face of `unit` (`group` per unit, -1 none; `model` its model-list index),
    // or an object's shape (`owner` its intro uid).
    std::string unit;
    int group = -1;
    std::optional<uint32_t> model;
    int32_t owner = 0;
    uint8_t material = 0, mask = 0, flags = 0;
    uint16_t clientFlags = 0;
    std::optional<glm::vec3> jolt;   // ray: Jolt's narrow phase on the same segment (Scene::castSegments), when it hits
    std::vector<collision::Hit> overlaps; // overlap: the faces within the capsule's radius
};

struct PhysicsViewState {
    // Show menu > Physics (persisted under /viewport/physics)
    bool dynamics = true; // with Collision: the moving solids too
    bool shapes = false, constraints = false, contacts = false, velocities = false, bounds = false, centres = false;
    bool sleeping = true, lara = false, cameras = false;
    size_t lines = 0; // the last frame's physics overlay lines (shapes, constraints, Lara, cameras, the query)
    // query tool: a click in the viewport runs it (instead of selecting) while it is not Off
    PhysicsQuery query = PhysicsQuery::Off;
    float radius = 79.01f, height = 512, maxDistance = 30000; // capsule: Lara's standing proxy by default
    float probeAbove = 110, probeBelow = 220;                 // ground probe: Player's step up / down window
    uint8_t mask = collision::kSolidMask;
    std::optional<QueryResult> last; // the last click's (pinned)
    std::optional<QueryResult> hover; // under the cursor this frame (drawn, not kept)
    // body list
    int kindFilter = -1, layerFilter = -1, sleepFilter = 0; // -1: any; sleep 0 any, 1 awake, 2 asleep
    std::optional<std::pair<physics::Scene::DebugKind, uint64_t>> body; // the inspected body
    // statistics: physics milliseconds per tick (World::tickTimes over the ticks between frames)
    double stepMs = 0, lastPhysicsMs = 0;
    uint64_t lastTicks = 0;
    std::map<std::string, std::shared_ptr<const physics::ObjectPhysics>> objectPhysics; // by object name (null: none)
};

// ---- bodies ----
struct BodyRow {
    physics::Scene::BodyDebug d;
    int32_t uid = 0;            // game::bodyOwner (0: none)
    std::optional<edit::Key> key; // its instance in the index
    std::string object;         // the uid's script object name ("" none)
};
std::vector<BodyRow> physicsBodies(EditorContext& ctx);
// The object's collision primitives (bigfile object DRM, as World loads them); null: none / unreadable.
const physics::ObjectPhysics* objectPhysics(EditorContext& ctx, const std::string& name);

// ---- terrain groups ----
struct TerrainGroupRow {
    std::string unit;
    uint32_t group = 0;            // in the unit's collision
    std::optional<uint32_t> model; // its model-list index (the override's and the scripts' key; none: not toggleable)
    bool enabled = true;           // now
    size_t faces = 0;
    std::optional<bool> overridden; // the project's override, if any
};
std::vector<TerrainGroupRow> terrainGroups(EditorContext& ctx);
// One undoable override (null: the data's own); the unit re-enters. "" = done, else why not.
std::string setTerrainGroup(EditorContext& ctx, const std::string& unit, uint32_t model, nlohmann::json enabled);

// ---- queries ----
// The query of the tool (state.query) along the view ray through a logical point (nullopt: off / no ray).
std::optional<QueryResult> runPhysicsQuery(EditorContext& ctx, PhysicsQuery q, glm::vec2 logical);
// A viewport click: runs and pins the tool's query when one is selected. true: consumed (no selection).
bool physicsQueryClick(EditorContext& ctx, glm::vec2 logical);
std::string describe(const QueryResult& r); // one line for the panel / log

// ---- per frame ----
void physicsFrame(EditorContext& ctx); // contact recording, statistics, the hover query
void physicsOverlayLines(EditorContext& ctx, std::vector<render::DebugLine>& out);
void physicsShowItems(EditorContext& ctx); // the Show menu's Physics section
void loadPhysicsView(EditorContext& ctx);
void savePhysicsView(EditorContext& ctx);
bool* physicsToggle(EditorContext& ctx, std::string_view key); // a Show menu flag by its preference key; null: none

// ---- editor test (EditorTest.hpp lists them) ----
std::optional<std::string> physicsTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s);
std::optional<nlohmann::json> physicsTestProbe(EditorContext& ctx, const std::string& name);

} // namespace ou::editor
