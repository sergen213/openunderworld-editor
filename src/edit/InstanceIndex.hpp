// Every placed thing of the World's loaded units (docs/ARCHITECTURE.md §4 "Instance identity"): intros (props, markers,
// dormant and hidden ones, triggers, doors, enemies, ...), IMF static meshes, unit lights and portals, joined with the
// runtime stores (script objects, enemies, collision, render meshes tagged "@intro <uid>"). Read only; the outliner,
// details panel and picking read it.
#pragma once

#include "edit/Key.hpp"
#include "game/Game.hpp"
#include "scene/Assets.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ou::edit {

enum class Category : uint8_t {
    Prop,        // a placed object without script, kind or gameplay role
    Marker,      // objectId 0xFFFA: a pure marker
    Scripted,    // runs an intro script (no more specific role)
    Trigger,     // script::Kind Volume / Plane
    Door,        // script::Kind Door
    Switch,      // script::Kind Switch
    Enemy,       // an ai::Enemies member
    Pickup,      // UnitData::pickups / weaponPickups
    Breakable,   // UnitData::breakables
    Checkpoint,  // UnitData::checkpoints
    Grapple,     // UnitData::grapples
    Vehicle,     // UnitData::vehicles
    Water,       // `watervolume` intros (collision markup type 10)
    Cinematic,   // `cinematic_object` intros
    PlayerStart, // `player` intros (findSpawn)
    Imf,
    Light,
    Portal,
};
const char* categoryName(Category c);

struct Instance {
    Key key;
    std::string name;     // what the outliner shows: object name (objectlist.txt), "imf <model>", "light 3", "portal -> unit"
    std::string typeName; // objectlist.txt name for intros, else empty
    uint16_t objectId = 0;
    uint32_t scriptId = 0; // intros: the intro script section (0 none)
    Category category = Category::Prop;
    glm::mat4 local{1}, world{1};                     // unit frame / world frame (+ LoadedUnit::offset); intros T Rx Ry Rz S
    std::optional<std::array<glm::vec3, 2>> bounds;  // world AABB {min, max}: collision, else render meshes, else none
    bool dormant = false, hidden = false, scripted = false, collider = false, editorCreated = false;
    bool object = false; // has a script::Object (World::script().find(uid))
    bool enemy = false;
    std::vector<size_t> meshes; // indices into the scene passed to build (tagged "@intro <uid>", IMFs by placement)
};

class InstanceIndex {
public:
    // Rebuilds from the World's loaded units (each re-parsed from UnitData::drm with formats::parseUnit: the published
    // overrides apply), objectlist.txt names, and an optional composed render scene (world-frame mesh transforms, the
    // host's) for mesh links and bounds. `kinds`: the script objects categories come from (Trigger / Door / Switch /
    // Scripted) when not the World's own — before the first tick the World has none, so the editor passes a preview
    // runtime (EditorContext::scriptView); Instance::object / hidden stay the World's.
    void build(const game::World& w, const std::map<uint16_t, std::string>& names, const scene::SceneData* scene = nullptr,
               const script::Runtime* kinds = nullptr);
    // build() when the World's units, script objects, enemies or the scene changed since the last build (or after
    // invalidate()). True when it rebuilt.
    bool refresh(const game::World& w, const std::map<uint16_t, std::string>& names, const scene::SceneData* scene = nullptr,
                 const script::Runtime* kinds = nullptr);
    void invalidate() { signature_.reset(); }

    const std::vector<Instance>& all() const { return items_; }
    const Instance* find(const Key& k) const;
    std::optional<Key> keyForUid(int32_t uid) const;   // intros: uids are unique across units
    std::optional<Key> keyForMesh(size_t mesh) const;   // a scene mesh's instance
    size_t count(Category c) const;

private:
    std::vector<Instance> items_;
    std::map<Key, size_t> byKey_;
    std::map<int32_t, size_t> byUid_;
    std::map<size_t, size_t> byMesh_;
    std::optional<std::array<uint64_t, 5>> signature_;
};

// The intro uid in a render mesh's origin tag (" @intro <uid>", formats::loadLevelScene), nullopt for none.
std::optional<int32_t> introUidOfMesh(std::string_view origin);

} // namespace ou::edit
