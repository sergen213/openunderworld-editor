#include "edit/Commands.hpp"
#include "edit/Organization.hpp"

#include "game/EventGraph.hpp"

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/euler_angles.hpp>

#include <algorithm>
#include <mutex>
#include <set>

namespace ou::edit {

glm::mat4 toMatrix(const Transform& t) {
    return glm::translate(glm::mat4(1), t.position) * glm::rotate(glm::mat4(1), t.rotation.x, {1, 0, 0}) *
           glm::rotate(glm::mat4(1), t.rotation.y, {0, 1, 0}) * glm::rotate(glm::mat4(1), t.rotation.z, {0, 0, 1}) *
           glm::scale(glm::mat4(1), t.scale);
}

Transform fromMatrix(const glm::mat4& m) {
    Transform t;
    t.position = glm::vec3(m[3]);
    t.scale = {glm::length(glm::vec3(m[0])), glm::length(glm::vec3(m[1])), glm::length(glm::vec3(m[2]))};
    glm::mat4 r(1);
    for (int c = 0; c < 3; ++c) r[c] = glm::vec4(glm::vec3(m[c]) / (t.scale[c] > 0 ? t.scale[c] : 1.0f), 0);
    glm::extractEulerAngleXYZ(r, t.rotation.x, t.rotation.y, t.rotation.z); // R = Rx * Ry * Rz
    return t;
}

OriginalUnits originalUnits(const cdc::BigfileSet& bigfile) {
    auto cache = std::make_shared<std::map<std::string, std::optional<formats::Unit>>>();
    auto lock = std::make_shared<std::mutex>();
    return [&bigfile, cache, lock](const std::string& unit) -> std::optional<formats::Unit> {
        const std::scoped_lock l(*lock);
        if (const auto it = cache->find(unit); it != cache->end()) return it->second;
        std::optional<formats::Unit> u;
        try {
            if (auto bytes = bigfile.read("pc-w\\" + unit + ".drm")) u = formats::parseOriginalUnit(cdc::parseDrm(std::move(*bytes)));
        } catch (const cdc::FormatError&) {
        }
        return (*cache)[unit] = std::move(u);
    };
}

namespace {
json vec(glm::vec3 v) { return json::array({v.x, v.y, v.z}); }
// A record as the engine writes it (formats::overridesToJson: every field of its version, the same spelling).
json lightJson(const formats::LightValues& v) {
    formats::UnitOverrides o;
    o.lights[0] = {v, v};
    return json::parse(formats::overridesToJson("u", o))["lights"]["0"]["values"];
}
json environmentJson(const formats::EnvironmentValues& v) {
    formats::UnitOverrides o;
    o.environment = formats::EnvironmentOverride{v, v};
    return json::parse(formats::overridesToJson("u", o))["environment"]["values"];
}
json matrixJson(const float m[16]) { return json(std::vector<float>(m, m + 16)); }
bool scaled(glm::vec3 s) { return s != glm::vec3(1); }
} // namespace

// Edits the documents as it goes, recording each key's first `before` and last `after`; revert() undoes them.
struct Commands::Builder {
    Project& project;
    Transaction t;
    void set(const std::string& unit, const std::string& section, const std::string& key, json value) {
        Document& d = project.document(unit);
        json before = d.get(section, key);
        d.set(section, key, value);
        const auto it = std::ranges::find_if(t.changes, [&](const Change& c) { return c.unit == unit && c.section == section && c.key == key; });
        if (it != t.changes.end()) it->after = std::move(value);
        else t.changes.push_back({unit, section, key, std::move(before), std::move(value)});
    }
    void revert() {
        for (auto it = t.changes.rbegin(); it != t.changes.rend(); ++it) project.document(it->unit).set(it->section, it->key, it->before);
        t.changes.clear();
    }
};

Commands::Commands(Project& project, History& history, OriginalUnits originals)
    : project_(project), history_(history), originals_(std::move(originals)) {
    history_.setApplier([this](const Transaction& t, bool undo) {
        write(t, undo);
        live(t, undo);
    });
}

void Commands::attach(game::World* world, const cdc::BigfileSet* bigfile) {
    world_ = world, bigfile_ = bigfile;
    if (bigfile_) {
        publishAnims(true); // before the unit overrides: the world's clips first
        publish();
    }
}

std::pair<std::string, std::string> Commands::address(const Key& k) {
    switch (k.kind) {
    case Kind::Intro: return {formats::isEditorUid(int32_t(k.id)) ? "added" : "intros", std::to_string(k.id)};
    case Kind::Imf: return {"imfs", std::to_string(k.id)};
    case Kind::Light: return {"lights", std::to_string(k.id)};
    case Kind::Portal: break;
    }
    return {};
}

json Commands::meta(const Key& key) const {
    const Document* d = project_.find(key.unit);
    const json m = d ? d->get("editor", key.local()) : json();
    return m.is_object() ? m : json::object();
}

bool Commands::locked(const Key& key) const {
    const json m = meta(key);
    return m.value("locked", false) || layerLocked(project_.settings(), m);
}

Result Commands::replaceDocument(const std::string& unit, const Document& doc, std::string label) {
    Builder b{project_, {}};
    const Document& now = project_.document(unit);
    for (const auto& [s, kind, engine] : Document::kSections) {
        std::set<std::string> keys;
        for (const auto& [k, v] : now.section(s).items()) keys.insert(k);
        for (const auto& [k, v] : doc.section(s).items()) keys.insert(k);
        for (const auto& k : keys)
            if (json v = doc.get(s, k); v != now.get(s, k)) b.set(unit, s, k, std::move(v));
    }
    return commit(b, std::move(label), 0);
}

void Commands::beginBatch() { batch_ = Transaction{}; }

Result Commands::endBatch(std::string label, bool keep) {
    if (!batch_) return {false, "no batch open", {}, {}};
    Builder b{project_, std::move(*batch_)};
    batch_.reset();
    if (!keep) return b.revert(), Result{};
    b.t.label = std::move(label);
    if (b.t.changes.empty()) return {};
    live(b.t, false);
    history_.push(std::move(b.t));
    return {};
}

std::optional<formats::Unit> Commands::effectiveUnit(const std::string& unit) const {
    auto u = originals_ ? originals_(unit) : std::nullopt;
    if (!u) return u;
    if (const Document* d = project_.find(unit)) formats::applyOverrides(*u, d->overrides());
    return u;
}

std::optional<Transform> Commands::transform(const Key& key) const {
    const auto u = effectiveUnit(key.unit);
    if (!u) return std::nullopt;
    switch (key.kind) {
    case Kind::Intro:
        for (const auto& in : u->intros)
            if (in.uniqueId == key.id)
                return Transform{{in.position[0], in.position[1], in.position[2]},
                                 {in.rotation[0], in.rotation[1], in.rotation[2]},
                                 in.scaled() ? glm::vec3(in.scale[0], in.scale[1], in.scale[2]) : glm::vec3(1)};
        return std::nullopt;
    case Kind::Imf:
        if (size_t(key.id) < u->imfs.size()) return fromMatrix(glm::make_mat4(u->imfs[size_t(key.id)].matrix));
        return std::nullopt;
    case Kind::Light:
        if (size_t(key.id) < u->environment.lights.size()) {
            const auto& l = u->environment.lights[size_t(key.id)];
            return Transform{{l.position[0], l.position[1], l.position[2]}, {}, glm::vec3(1)};
        }
        return std::nullopt;
    case Kind::Portal: break;
    }
    return std::nullopt;
}

Result Commands::commit(Builder& b, std::string label, uint64_t mergeKey) {
    Result r;
    std::set<std::string> units;
    for (const auto& c : b.t.changes) units.insert(c.unit);
    for (const auto& unit : units) { // the documents must stay valid for their units (and parse at all)
        const Document& d = project_.document(unit);
        std::vector<std::string> problems;
        if (const auto orig = originals_ ? originals_(unit) : std::nullopt) problems = d.validate(*orig);
        else try {
                (void)d.overrides();
            } catch (const cdc::FormatError& e) {
                problems.push_back(e.what());
            }
        if (!problems.empty()) {
            b.revert();
            r.ok = false, r.error = problems.front();
            return r;
        }
    }
    b.t.label = std::move(label), b.t.mergeKey = mergeKey;
    if (b.t.changes.empty()) return r;
    if (batch_) { // recorded (validated); applied live and pushed by endBatch
        for (auto& c : b.t.changes) {
            const auto it = std::ranges::find_if(batch_->changes, [&](const Change& x) { return x.unit == c.unit && x.section == c.section && x.key == c.key; });
            if (it != batch_->changes.end()) it->after = std::move(c.after);
            else batch_->changes.push_back(std::move(c));
        }
        return r;
    }
    live(b.t, false);
    history_.push(std::move(b.t));
    return r;
}

void Commands::write(const Transaction& t, bool undo) {
    const auto set = [&](const Change& c, const json& v) {
        if (c.section == kGraphSection) project_.setGraph(c.unit, v); // event graphs: their own files
        else if (c.section == kAnimSection) project_.setAnim(c.unit, v); // animation edits: animations/<object>.json
        else project_.document(c.unit).set(c.section, c.key, v);
    };
    if (undo)
        for (auto it = t.changes.rbegin(); it != t.changes.rend(); ++it) set(*it, it->before);
    else
        for (const auto& c : t.changes) set(c, c.after);
}

Result Commands::setGraph(const std::string& unit, json graph, std::string label, uint64_t mergeKey) {
    if (!graph.is_null()) {
        try {
            if (game::graph::fromJson(graph).unit != unit) return {false, "the graph names another unit"};
        } catch (const std::exception& e) {
            return {false, e.what()};
        }
    }
    Transaction t{std::move(label), {Change{unit, kGraphSection, kGraphSection, project_.graph(unit), graph}}, mergeKey};
    if (t.changes[0].before == t.changes[0].after) return {};
    project_.setGraph(unit, std::move(graph));
    history_.push(std::move(t));
    return {};
}

Result Commands::setAnimEdits(const std::string& object, json doc, std::string label, uint64_t mergeKey) {
    if (!doc.is_null()) {
        try {
            std::string named;
            const auto edits = anim::readObjectAnimEdits(doc.dump(), &named);
            if (named != object) return {false, "the document names another object (" + named + ")"};
            for (const auto& c : edits.clips) anim::encodeClip(c.clip);
            if (edits.empty()) doc = nullptr; // nothing left to say: the object is the retail one again
        } catch (const std::exception& e) {
            return {false, e.what()};
        }
    }
    Transaction t{std::move(label), {Change{object, kAnimSection, kAnimSection, project_.anim(object), doc}}, mergeKey};
    if (t.changes[0].before == t.changes[0].after) return {};
    project_.setAnim(object, std::move(doc));
    live(t, false);
    history_.push(std::move(t));
    return {};
}

Result Commands::setSfxMarker(const std::string& unit, size_t index, json record, std::string label, uint64_t mergeKey) {
    if (!record.is_null()) {
        try { // what the engine will read: the whole document with this record
            json doc = {{"schema", "ou-unit-overrides"}, {"version", formats::kOverridesVersion}, {"unit", unit}};
            doc[kSfxSection][std::to_string(index)] = record;
            formats::overridesFromJson(doc.dump());
        } catch (const std::exception& e) {
            return {false, e.what()};
        }
    }
    const std::string key = std::to_string(index);
    Transaction t{std::move(label), {Change{unit, kSfxSection, key, project_.document(unit).get(kSfxSection, key), record}}, mergeKey};
    if (t.changes[0].before == t.changes[0].after) return {};
    project_.document(unit).set(kSfxSection, key, std::move(record));
    live(t, false);
    history_.push(std::move(t));
    return {};
}

void Commands::reloadWorldAnims() {
    animsPending_ = false;
    if (hooks.beforeReenter) hooks.beforeReenter(); // World::reloadAnims re-enters the unit
    world_->reloadAnims();
    if (hooks.afterReenter) hooks.afterReenter();
}

void Commands::publishAnims(bool reload) {
    const bool had = anim::animOverrides() != nullptr;
    anim::setAnimOverrides(project_.animSet()); // an empty set clears
    if (!reload) animsPending_ = true;
    else if (world_ && (had || anim::animOverrides())) reloadWorldAnims();
}

void Commands::publish() {
    if (!bigfile_) return;
    auto set = project_.overrides();
    if (hooks.preview) hooks.preview(set);
    formats::setUnitOverrides(*bigfile_, std::move(set));
    unpublished_ = false;
}

void Commands::flush() {
    if (unpublished_) publish();
    if (animsPending_ && world_) reloadWorldAnims(); // a drag of keys: the world re-reads once, at its end
    if (deferredReenter_ && world_) {
        deferredReenter_ = false;
        if (hooks.beforeReenter) hooks.beforeReenter();
        world_->reenterUnit();
        if (hooks.afterReenter) hooks.afterReenter();
    }
}

void Commands::endDrag() {
    history_.endMerge();
    flush();
}

void Commands::live(const Transaction& t, bool undo) {
    if (!bigfile_) return;
    bool reenter = false, moves = false, data = false, anims = false;
    std::vector<std::pair<std::string, int32_t>> moved;
    const auto loaded = [&](const std::string& unit) {
        return world_ && std::ranges::any_of(world_->units(), [&](const game::LoadedUnit& u) { return u.data.name == unit; });
    };
    for (const auto& c : t.changes) {
        if (c.section == kAnimSection) {
            anims = true;
            continue;
        }
        if (c.section == "editor" || c.section == kGraphSection) continue; // graphs: the editor's GraphRuntime reads the project
        data = true;
        if (c.section == kSfxSection) continue; // sound data: GameSound re-reads the markers once the overrides are published
        if (c.section == "meshes") { // geometry and collision of the unit: a reload (scene rebuilt before it)
            reenter |= loaded(c.unit);
            continue;
        }
        if (c.section == "imfs" || c.section == "lights" || c.section == "environment") { // render data only: re-decode the unit's scene
            if (hooks.unitDataChanged) hooks.unitDataChanged(c.unit);
            continue;
        }
        if (!loaded(c.unit)) continue;
        if (c.section == "terrainGroups") { // read as the unit's collision loads
            reenter = true;
            continue;
        }
        const json& from = undo ? c.after : c.before;
        const json& to = undo ? c.before : c.after;
        // A move: the record exists on both sides (a retail intro's absent record = the original) and differs only in
        // its placement.
        const auto strip = [](json r) {
            if (r.is_null()) r = json::object();
            for (const char* k : {"position", "rotation", "scale"}) r.erase(k);
            return r;
        };
        const bool exists = c.section == "intros" || (!from.is_null() && !to.is_null());
        if (exists && strip(from) == strip(to) && !(to.is_object() && to.value("deleted", false))) moved.emplace_back(c.unit, std::stoi(c.key)), moves = true;
        else reenter = true;
    }
    if (anims) publishAnims(t.mergeKey == 0 || undo);
    if (!data) return;
    if (reenter || !moves || !world_) publish();
    else unpublished_ = true; // a move: the live world takes it below; published at the drag's end (flush)
    if (!world_) return;
    if (!reenter)
        for (const auto& [unit, uid] : moved) {
            const auto tr = transform(Key{unit, Kind::Intro, uid});
            if (!tr) continue;
            const auto e = world_->setIntroPlacement(unit, uid, tr->position, tr->rotation, tr->scale);
            if (!e) continue;
            if (e->needsReenter) {
                if (undo || t.mergeKey == 0) {
                    reenter = true;
                    break;
                }
                deferredReenter_ = true; // a drag: one reload when it ends (flush), the meshes follow meanwhile
            }
            if (hooks.moved) hooks.moved(unit, uid, e->world);
        }
    if (reenter) {
        if (unpublished_) publish();
        if (hooks.beforeReenter) hooks.beforeReenter();
        world_->reenterUnit();
        if (hooks.afterReenter) hooks.afterReenter();
    }
}

Result Commands::setTransform(std::span<const Key> keys, std::span<const Transform> transforms, uint64_t mergeKey) {
    Result r;
    if (keys.size() != transforms.size()) return {false, "one transform per key", {}, {}};
    Builder b{project_, {}};
    int changed = 0;
    for (size_t i = 0; i < keys.size(); ++i) {
        const Key& k = keys[i];
        const Transform& tr = transforms[i];
        // which parts change (1 position, 2 rotation, 4 scale), from the first key: one effective unit per call (drags)
        if (const auto now = i == 0 ? transform(k) : std::nullopt) {
            const auto differs = [](glm::vec3 a, glm::vec3 b, float eps) { return glm::any(glm::greaterThan(glm::abs(a - b), glm::vec3(eps))); };
            const bool posed = k.kind != Kind::Light; // lights take only the position
            changed |= (differs(now->position, tr.position, 1e-3f) ? 1 : 0) | (posed && differs(now->rotation, tr.rotation, 1e-4f) ? 2 : 0) |
                       (posed && differs(now->scale, tr.scale, 1e-4f) ? 4 : 0);
        }
        if (locked(k)) {
            b.revert();
            return {false, k.local() + " is locked", {}, {}};
        }
        const auto [section, key] = address(k);
        if (section.empty()) {
            b.revert();
            return {false, "portals cannot be moved (their placement links two units)", {}, {}};
        }
        json rec = project_.document(k.unit).get(section, key);
        if (k.kind == Kind::Intro) {
            if (section == "added" && rec.is_null()) {
                b.revert();
                return {false, k.local() + " does not exist", {}, {}};
            }
            if (rec.is_null()) rec = json::object();
            rec["position"] = vec(tr.position), rec["rotation"] = vec(tr.rotation);
            if (scaled(tr.scale) || rec.contains("scale")) rec["scale"] = vec(tr.scale);
        } else {
            const auto orig = originals_ ? originals_(k.unit) : std::nullopt;
            if (!orig) {
                b.revert();
                return {false, k.unit + ": original unit data unavailable", {}, {}};
            }
            if (k.kind == Kind::Imf) {
                if (size_t(k.id) >= orig->imfs.size()) return b.revert(), Result{false, k.local() + " does not exist", {}, {}};
                if (rec.is_null()) rec = {{"original", matrixJson(orig->imfs[size_t(k.id)].matrix)}};
                const glm::mat4 m = toMatrix(tr);
                rec["matrix"] = matrixJson(glm::value_ptr(m));
            } else {
                if (size_t(k.id) >= orig->environment.lights.size()) return b.revert(), Result{false, k.local() + " does not exist", {}, {}};
                if (rec.is_null()) {
                    const json l = lightJson(formats::LightValues::of(orig->environment.lights[size_t(k.id)]));
                    rec = {{"original", l}, {"values", l}};
                }
                rec["values"]["position"] = vec(tr.position);
            }
        }
        b.set(k.unit, section, key, std::move(rec));
    }
    // The label says what changed: a rotate or scale (whose pivot may also move positions) is not a "Move".
    const char* verb = (changed & 6) == 6 ? "Transform" : changed & 2 ? "Rotate" : changed & 4 ? "Scale" : changed & 1 ? "Move" : "Transform";
    return commit(b, std::string(verb) + " " + (keys.size() == 1 ? keys[0].local() : std::to_string(keys.size()) + " instances"), mergeKey);
}

Result Commands::setEnvironment(const std::string& unit, std::string_view field, json value) {
    Builder b{project_, {}};
    if (field.empty()) { // the unit's own environment again
        if (!value.is_null()) return {false, "an environment field is needed", {}, {}};
        b.set(unit, "environment", "original", nullptr), b.set(unit, "environment", "values", nullptr);
        return commit(b, "Reset the environment of " + unit, 0);
    }
    json values = project_.document(unit).get("environment", "values");
    if (values.is_null()) {
        const auto orig = originals_ ? originals_(unit) : std::nullopt;
        if (!orig) return {false, unit + ": original unit data unavailable", {}, {}};
        values = environmentJson(formats::EnvironmentValues::of(orig->environment));
        b.set(unit, "environment", "original", values);
    }
    try {
        values[json::json_pointer("/" + std::string(field))] = std::move(value);
    } catch (const json::exception& e) {
        return {false, std::string(field) + ": " + e.what(), {}, {}};
    }
    b.set(unit, "environment", "values", std::move(values));
    return commit(b, "Set " + std::string(field) + " of " + unit + "'s environment", 0);
}

Result Commands::setWater(const std::string& unit, int32_t uid, const json& original, std::string_view field, json value) {
    Builder b{project_, {}};
    const std::string key = std::to_string(uid);
    if (field.empty()) { // the intro's own values again
        if (!value.is_null()) return {false, "a water field is needed", {}, {}};
        b.set(unit, "water", key, nullptr);
        return commit(b, "Reset water " + key + " of " + unit, 0);
    }
    json rec = project_.document(unit).get("water", key);
    if (rec.is_null()) rec = {{"original", original}, {"values", original}};
    try {
        rec[json::json_pointer("/values/" + std::string(field))] = std::move(value);
    } catch (const json::exception& e) {
        return {false, std::string(field) + ": " + e.what(), {}, {}};
    }
    b.set(unit, "water", key, std::move(rec));
    return commit(b, "Set " + std::string(field) + " of water " + key, 0);
}

Result Commands::setTerrainGroup(const std::string& unit, uint32_t model, json enabled) {
    if (!enabled.is_null() && !enabled.is_boolean()) return {false, "a terrain group is on (true), off (false) or reset (null)", {}, {}};
    const std::string key = std::to_string(model);
    if (project_.document(unit).get("terrainGroups", key) == enabled) return {false, "terrain group " + key + " already so", {}, {}};
    Builder b{project_, {}};
    const std::string what = enabled.is_null() ? "Reset" : enabled.get<bool>() ? "Enable" : "Disable";
    b.set(unit, "terrainGroups", key, std::move(enabled));
    return commit(b, what + " terrain group " + key + " of " + unit, 0);
}

Result Commands::setTrigger(const std::string& unit, int32_t uid, const json& original, std::string_view field, json value) {
    Builder b{project_, {}};
    const std::string key = std::to_string(uid);
    if (field.empty() && value.is_null()) {
        if (original.is_null()) return {false, "an intro without data has no shape of its own", {}, {}};
        b.set(unit, "triggers", key, nullptr);
        return commit(b, "Reset trigger " + key + " of " + unit, 0);
    }
    json rec = project_.document(unit).get("triggers", key);
    if (rec.is_null()) {
        if (original.is_null() && !field.empty()) return {false, "trigger " + key + " has no shape to edit", {}, {}};
        rec = original.is_null() ? json::object() : json{{"original", original}, {"values", original}};
    }
    try {
        if (field.empty()) rec["values"] = std::move(value); // the whole shape
        else rec[json::json_pointer("/values/" + std::string(field))] = std::move(value);
    } catch (const json::exception& e) {
        return {false, std::string(field) + ": " + e.what(), {}, {}};
    }
    b.set(unit, "triggers", key, std::move(rec));
    return commit(b, "Set " + std::string(field) + " of trigger " + key, 0);
}

Result Commands::setProperty(const Key& k, std::string_view field, json value) {
    if (locked(k)) return {false, k.local() + " is locked", {}, {}};
    const auto [section, key] = address(k);
    if (section.empty()) return {false, "portals have no editable properties", {}, {}};
    json rec = project_.document(k.unit).get(section, key);
    if (rec.is_null()) {
        if (section == "added") return {false, k.local() + " does not exist", {}, {}};
        rec = json::object();
        if (section != "intros") { // IMF / light records carry their originals
            const auto orig = originals_ ? originals_(k.unit) : std::nullopt;
            if (!orig) return {false, k.unit + ": original unit data unavailable", {}, {}};
            if (section == "imfs" && size_t(k.id) < orig->imfs.size())
                rec = {{"original", matrixJson(orig->imfs[size_t(k.id)].matrix)}, {"matrix", matrixJson(orig->imfs[size_t(k.id)].matrix)}};
            else if (section == "lights" && size_t(k.id) < orig->environment.lights.size()) {
                const json l = lightJson(formats::LightValues::of(orig->environment.lights[size_t(k.id)]));
                rec = {{"original", l}, {"values", l}};
            } else
                return {false, k.local() + " does not exist", {}, {}};
        }
    }
    try {
        rec[json::json_pointer("/" + std::string(field))] = std::move(value);
    } catch (const json::exception& e) {
        return {false, std::string(field) + ": " + e.what(), {}, {}};
    }
    Builder b{project_, {}};
    b.set(k.unit, section, key, std::move(rec));
    return commit(b, "Set " + std::string(field) + " of " + k.local(), 0);
}

Result Commands::duplicate(std::span<const Key> keys, glm::vec3 offset) {
    Builder b{project_, {}};
    Result r;
    for (const Key& k : keys) {
        if (k.kind != Kind::Intro) return b.revert(), Result{false, "only placed instances (intros) can be duplicated", {}, {}};
        const auto u = effectiveUnit(k.unit);
        const formats::Intro* in = nullptr;
        if (u)
            for (const auto& i : u->intros)
                if (i.uniqueId == k.id) in = &i;
        if (!in) return b.revert(), Result{false, k.local() + " does not exist", {}, {}};
        // copyOf names an original intro: a duplicate of an editor copy copies that copy's source
        json copyOf = formats::isEditorUid(int32_t(k.id)) ? project_.document(k.unit).get("added", std::to_string(k.id)).value("copyOf", json())
                                                          : json(k.id);
        const int32_t uid = project_.allocateUid();
        json rec = {{"uid", uid}, {"objectId", in->objectId},
                    {"position", vec(glm::vec3(in->position[0], in->position[1], in->position[2]) + offset)},
                    {"rotation", vec({in->rotation[0], in->rotation[1], in->rotation[2]})},
                    {"flags", std::vector<int>(in->flags, in->flags + 4)}, {"marker", in->marker}};
        if (!copyOf.is_null()) rec["copyOf"] = copyOf;
        if (in->scaled()) rec["scale"] = vec({in->scale[0], in->scale[1], in->scale[2]});
        // its trigger shape too (an editor volume has no other; a copied retail one keeps the data check)
        if (json tr = project_.document(k.unit).get("triggers", std::to_string(k.id)); !tr.is_null()) b.set(k.unit, "triggers", std::to_string(uid), std::move(tr));
        b.set(k.unit, "added", std::to_string(uid), std::move(rec));
        r.created.push_back({k.unit, Kind::Intro, uid});
    }
    auto c = commit(b, keys.size() == 1 ? "Duplicate " + keys[0].local() : "Duplicate " + std::to_string(keys.size()) + " instances", 0);
    if (!c.ok) return c;
    return r;
}

Result Commands::create(const std::string& unit, uint16_t objectId, const Transform& t) {
    Builder b{project_, {}};
    const int32_t uid = project_.allocateUid();
    json rec = {{"uid", uid}, {"objectId", objectId}, {"position", vec(t.position)}, {"rotation", vec(t.rotation)},
                {"flags", {0, 0, 0, 0}}, {"marker", 0}};
    if (scaled(t.scale)) rec["scale"] = vec(t.scale);
    b.set(unit, "added", std::to_string(uid), std::move(rec));
    auto r = commit(b, "Create object " + std::to_string(objectId), 0);
    if (r.ok) r.created.push_back({unit, Kind::Intro, uid});
    return r;
}

Result Commands::place(const std::string& unit, uint16_t objectId, const Transform& t, std::optional<int32_t> copyOf,
                       std::array<uint8_t, 4> flags, json trigger) {
    Builder b{project_, {}};
    const int32_t uid = project_.allocateUid();
    json rec = {{"uid", uid}, {"objectId", objectId}, {"position", vec(t.position)}, {"rotation", vec(t.rotation)},
                {"flags", std::vector<int>(flags.begin(), flags.end())}, {"marker", 0}};
    if (copyOf) rec["copyOf"] = *copyOf;
    if (scaled(t.scale)) rec["scale"] = vec(t.scale);
    b.set(unit, "added", std::to_string(uid), std::move(rec));
    if (!trigger.is_null()) b.set(unit, "triggers", std::to_string(uid), {{"values", std::move(trigger)}});
    auto r = commit(b, "Place object " + std::to_string(objectId), 0);
    if (r.ok) r.created.push_back({unit, Kind::Intro, uid});
    return r;
}

Result Commands::placeMesh(const std::string& unit, const std::string& asset, const Transform& t, bool collide) {
    const int32_t uid = project_.allocateMeshUid(unit);
    json rec = {{"uid", uid}, {"asset", asset}, {"position", vec(t.position)}, {"rotation", vec(t.rotation)}};
    if (scaled(t.scale)) rec["scale"] = vec(t.scale);
    if (collide) rec["collide"] = true;
    return setMesh(unit, uid, std::move(rec));
}

Result Commands::setMesh(const std::string& unit, int32_t uid, json record) {
    if (!record.is_null() && record.value("uid", 0) != uid) return {false, "the record's uid differs", {}, {}};
    Builder b{project_, {}};
    const json before = project_.document(unit).get("meshes", std::to_string(uid));
    const bool removing = record.is_null();
    if (removing && before.is_null()) return {false, "no project mesh " + std::to_string(uid), {}, {}};
    // The label names the change: a new placement, a removal, a different mesh asset (assignment), else a placement edit.
    const std::string id = std::to_string(uid);
    const std::string label = removing             ? "Remove project mesh " + id
                              : before.is_null()   ? "Place project mesh " + record.value("asset", std::string())
                              : before.value("asset", json()) != record.value("asset", json()) ? "Assign " + record.value("asset", std::string()) + " to project mesh " + id
                                                   : "Edit project mesh " + id;
    b.set(unit, "meshes", id, std::move(record));
    return commit(b, label, 0);
}

Result Commands::remove(std::span<const Key> keys) {
    Builder b{project_, {}};
    Result r;
    for (const Key& k : keys) {
        if (locked(k)) return b.revert(), Result{false, k.local() + " is locked", {}, {}};
        if (k.kind != Kind::Intro) return b.revert(), Result{false, "IMF placements, lights and portals have no tombstone in the data: they cannot be deleted", {}, {}};
        const auto [section, key] = address(k);
        json rec = project_.document(k.unit).get(section, key);
        if (section == "added") {
            if (rec.is_null()) return b.revert(), Result{false, k.local() + " does not exist", {}, {}};
            b.set(k.unit, section, key, json());
        } else {
            if (rec.is_null()) rec = json::object();
            rec["deleted"] = true;
            b.set(k.unit, section, key, std::move(rec));
        }
        if (!project_.document(k.unit).get("triggers", key).is_null()) b.set(k.unit, "triggers", key, json()); // no shape for a gone intro
        if (world_)
            for (const auto& o : world_->script().objects())
                for (const auto& [vt, targets] : o.links)
                    if (std::ranges::find(targets, int32_t(k.id)) != targets.end()) {
                        r.warnings.push_back(o.name + " " + std::to_string(o.uid) + " (" + o.unit + ") names " + k.local() + " in its script (function " +
                                             std::to_string(vt) + ")");
                        break;
                    }
    }
    auto c = commit(b, keys.size() == 1 ? "Delete " + keys[0].local() : "Delete " + std::to_string(keys.size()) + " instances", 0);
    if (!c.ok) return c;
    return r;
}

Result Commands::setMeta(std::span<const Key> keys, std::string_view field, json value) {
    static const std::set<std::string_view> fields{"label", "tags", "layer", "group", "locked", "hidden"};
    if (!fields.contains(field)) return {false, std::string(field) + ": not an editor metadata field", {}, {}};
    if ((field == "locked" || field == "hidden") && !value.is_null() && !value.is_boolean()) return {false, std::string(field) + ": expected a boolean", {}, {}};
    if (field == "tags" && !value.is_null() && !value.is_array()) return {false, "tags: expected an array", {}, {}};
    Builder b{project_, {}};
    for (const Key& k : keys) {
        json m = meta(k);
        if (value.is_null()) m.erase(std::string(field));
        else m[std::string(field)] = value;
        b.set(k.unit, "editor", k.local(), m.empty() ? json() : m);
    }
    const std::string what = keys.size() == 1 ? keys[0].local() : std::to_string(keys.size()) + " instances";
    const bool on = !value.is_null() && value != false;
    std::string label;
    if (field == "label") label = on ? "Rename " + what : "Clear the label of " + what;
    else if (field == "group") label = on && value.is_string() ? "Group " + what + " as " + value.get<std::string>() : "Ungroup " + what;
    else if (field == "layer") label = on && value.is_string() ? "Move " + what + " to layer " + value.get<std::string>() : "Take " + what + " off its layer";
    else if (field == "hidden") label = (on ? "Hide " : "Show ") + what;
    else if (field == "locked") label = (on ? "Lock " : "Unlock ") + what;
    else label = "Set the tags of " + what;
    return commit(b, label, 0);
}

} // namespace ou::edit
