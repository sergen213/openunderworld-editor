#include "edit/InstanceIndex.hpp"

#include "formats/Formats.hpp"
#include "formats/Overrides.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>

namespace ou::edit {

const char* categoryName(Category c) {
    switch (c) {
    case Category::Prop: return "Prop";
    case Category::Marker: return "Marker";
    case Category::Scripted: return "Scripted";
    case Category::Trigger: return "Trigger";
    case Category::Door: return "Door";
    case Category::Switch: return "Switch";
    case Category::Enemy: return "Enemy";
    case Category::Pickup: return "Pickup";
    case Category::Breakable: return "Breakable";
    case Category::Checkpoint: return "Checkpoint";
    case Category::Grapple: return "Grapple";
    case Category::Vehicle: return "Vehicle";
    case Category::Water: return "Water";
    case Category::Cinematic: return "Cinematic";
    case Category::PlayerStart: return "PlayerStart";
    case Category::Imf: return "Imf";
    case Category::Light: return "Light";
    case Category::Portal: return "Portal";
    }
    return "?";
}

std::optional<int32_t> introUidOfMesh(std::string_view origin) {
    const size_t at = origin.find(" @intro ");
    if (at == std::string_view::npos) return std::nullopt;
    const char* b = origin.data() + at + 8;
    int32_t uid = 0;
    const auto [end, ec] = std::from_chars(b, origin.data() + origin.size(), uid);
    if (ec != std::errc() || end == b) return std::nullopt;
    return uid;
}

namespace {
using Box = std::array<glm::vec3, 2>;
void grow(std::optional<Box>& b, glm::vec3 p) {
    if (!b) b = Box{p, p};
    else (*b)[0] = glm::min((*b)[0], p), (*b)[1] = glm::max((*b)[1], p);
}
glm::mat4 introLocal(const formats::Intro& in) {
    float m[16];
    formats::introMatrix(in, m);
    return glm::make_mat4(m);
}
// IMF placements are untagged beyond their model name: a mesh is matched by its placement's translation (world frame).
std::array<int64_t, 3> spot(glm::vec3 p) { return {std::llround(p.x * 16), std::llround(p.y * 16), std::llround(p.z * 16)}; }
} // namespace

void InstanceIndex::build(const game::World& w, const std::map<uint16_t, std::string>& names, const scene::SceneData* scene,
                          const script::Runtime* kinds) {
    items_.clear(), byKey_.clear(), byUid_.clear(), byMesh_.clear();
    const auto& rt = w.script();
    std::set<int32_t> enemies;
    for (const auto& e : w.enemies().all()) enemies.insert(e->uid());
    std::map<int32_t, std::optional<Box>> colliders; // uid -> world AABB of its collision
    for (const auto& d : w.collision().dynamics)
        if (d.shape)
            for (const auto& v : d.shape->vertices) grow(colliders[d.id], glm::vec3(d.transform * glm::vec4(v, 1)));
    std::map<std::array<int64_t, 3>, size_t> imfAt;

    for (const auto& lu : w.units()) {
        const auto& ud = lu.data;
        if (!ud.drm) continue;
        const formats::Unit unit = formats::parseUnit(*ud.drm);
        const glm::mat4 toWorld = glm::translate(glm::mat4(1), lu.offset);
        const auto has = [](const auto& list, int32_t uid, auto field) { return std::ranges::any_of(list, [&](const auto& r) { return r.*field == uid; }); };
        for (const auto& in : unit.intros) {
            Instance it;
            it.key = {ud.name, Kind::Intro, in.uniqueId};
            it.objectId = in.objectId, it.scriptId = in.scriptId;
            const auto n = names.find(in.objectId);
            it.typeName = n != names.end() ? n->second : in.objectId == formats::kMarkerObjectId ? "marker" : "object " + std::to_string(in.objectId);
            it.name = it.typeName + " " + std::to_string(in.uniqueId);
            it.local = introLocal(in), it.world = toWorld * it.local;
            it.dormant = formats::dormant(in), it.scripted = in.scriptId != 0, it.editorCreated = formats::isEditorUid(in.uniqueId);
            const script::Object* o = rt.find(in.uniqueId);
            it.object = o != nullptr, it.enemy = enemies.contains(in.uniqueId);
            it.hidden = formats::introHidden(in) || (o && o->hidden);
            const script::Object* k = kinds ? kinds->find(in.uniqueId) : o; // what decides the category
            if (const auto c = colliders.find(in.uniqueId); c != colliders.end()) it.collider = true, it.bounds = c->second;
            const std::string& t = it.typeName;
            it.category = it.enemy                                                                   ? Category::Enemy
                          : t == "watervolume"                                                       ? Category::Water
                          : has(ud.pickups, in.uniqueId, &game::Pickup::id) ||
                                    has(ud.weaponPickups, in.uniqueId, &game::WeaponPickup::id)    ? Category::Pickup
                          : has(ud.checkpoints, in.uniqueId, &game::Checkpoint::id)                ? Category::Checkpoint
                          : has(ud.breakables, in.uniqueId, &game::UnitData::BreakableIntro::uid)  ? Category::Breakable
                          : has(ud.grapples, in.uniqueId, &game::GrappleTarget::uid)               ? Category::Grapple
                          : has(ud.vehicles, in.uniqueId, &game::VehicleIntro::uid)                ? Category::Vehicle
                          : k && (k->kind == script::Kind::Volume || k->kind == script::Kind::Plane) ? Category::Trigger
                          : k && k->kind == script::Kind::Door                                      ? Category::Door
                          : k && k->kind == script::Kind::Switch                                    ? Category::Switch
                          : t == "cinematic_object"                                                  ? Category::Cinematic
                          : t == "player"                                                            ? Category::PlayerStart
                          : in.objectId == formats::kMarkerObjectId                                  ? Category::Marker
                          : in.scriptId || k                                                         ? Category::Scripted
                                                                                                     : Category::Prop;
            items_.push_back(std::move(it));
        }
        for (size_t i = 0; i < unit.imfs.size(); ++i) {
            Instance it;
            it.key = {ud.name, Kind::Imf, int64_t(i)};
            it.category = Category::Imf;
            it.name = "imf " + unit.imfs[i].name;
            it.local = glm::make_mat4(unit.imfs[i].matrix), it.world = toWorld * it.local;
            imfAt[spot(glm::vec3(it.world[3]))] = items_.size();
            items_.push_back(std::move(it));
        }
        for (size_t i = 0; i < unit.environment.lights.size(); ++i) {
            const auto& l = unit.environment.lights[i];
            Instance it;
            it.key = {ud.name, Kind::Light, int64_t(i)};
            it.category = Category::Light;
            it.name = std::string(l.type == 1 ? "spot light " : "light ") + std::to_string(i);
            it.local = glm::translate(glm::mat4(1), glm::vec3(l.position[0], l.position[1], l.position[2]));
            it.world = toWorld * it.local;
            it.hidden = !l.lit;
            const glm::vec3 c(it.world[3]);
            it.bounds = Box{c - glm::vec3(l.radius), c + glm::vec3(l.radius)};
            items_.push_back(std::move(it));
        }
        for (size_t i = 0; i < unit.portals.size(); ++i) {
            const auto& p = unit.portals[i];
            Instance it;
            it.key = {ud.name, Kind::Portal, int64_t(i)};
            it.category = Category::Portal;
            it.name = "portal -> " + p.toUnit;
            const glm::vec3 lo(p.min[0], p.min[1], p.min[2]), hi(p.max[0], p.max[1], p.max[2]);
            it.local = glm::translate(glm::mat4(1), (lo + hi) * 0.5f), it.world = toWorld * it.local;
            it.bounds = Box{lo + lu.offset, hi + lu.offset};
            items_.push_back(std::move(it));
        }
    }
    for (size_t i = 0; i < items_.size(); ++i) {
        byKey_[items_[i].key] = i;
        if (items_[i].key.kind == Kind::Intro) byUid_[int32_t(items_[i].key.id)] = i;
    }
    if (scene)
        for (size_t m = 0; m < scene->meshes.size(); ++m) {
            const auto& mesh = scene->meshes[m];
            std::optional<size_t> owner;
            if (const auto uid = introUidOfMesh(mesh.origin)) {
                if (const auto it = byUid_.find(*uid); it != byUid_.end()) owner = it->second;
            } else if (mesh.origin.find(" @imf ") != std::string::npos) {
                if (const auto it = imfAt.find(spot({mesh.transform[12], mesh.transform[13], mesh.transform[14]})); it != imfAt.end()) owner = it->second;
            }
            if (!owner) continue;
            Instance& it = items_[*owner];
            it.meshes.push_back(m);
            byMesh_[m] = *owner;
            if (it.collider) continue; // collision bounds win (they are what picking and gameplay meet)
            const glm::mat4 t = glm::make_mat4(mesh.transform);
            for (const auto& v : mesh.vertices) grow(it.bounds, glm::vec3(t * glm::vec4(v.position[0], v.position[1], v.position[2], 1)));
        }
    signature_ = {w.unitsVersion(), rt.objects().size(), w.enemies().version(), uint64_t(reinterpret_cast<uintptr_t>(scene)),
                  scene ? scene->meshes.size() : 0};
}

bool InstanceIndex::refresh(const game::World& w, const std::map<uint16_t, std::string>& names, const scene::SceneData* scene,
                            const script::Runtime* kinds) {
    const std::array<uint64_t, 5> now{w.unitsVersion(), w.script().objects().size(), w.enemies().version(),
                                      uint64_t(reinterpret_cast<uintptr_t>(scene)), scene ? scene->meshes.size() : 0};
    if (signature_ && *signature_ == now) return false;
    build(w, names, scene, kinds);
    return true;
}

const Instance* InstanceIndex::find(const Key& k) const {
    const auto it = byKey_.find(k);
    return it == byKey_.end() ? nullptr : &items_[it->second];
}

std::optional<Key> InstanceIndex::keyForUid(int32_t uid) const {
    const auto it = byUid_.find(uid);
    return it == byUid_.end() ? std::nullopt : std::optional<Key>(items_[it->second].key);
}

std::optional<Key> InstanceIndex::keyForMesh(size_t mesh) const {
    const auto it = byMesh_.find(mesh);
    return it == byMesh_.end() ? std::nullopt : std::optional<Key>(items_[it->second].key);
}

size_t InstanceIndex::count(Category c) const {
    return size_t(std::ranges::count(items_, c, &Instance::category));
}

} // namespace ou::edit
