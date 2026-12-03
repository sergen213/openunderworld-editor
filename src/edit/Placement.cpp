#include "edit/Placement.hpp"

#include "formats/Formats.hpp"
#include "formats/Overrides.hpp"
#include "game/Game.hpp"
#include "game/Progress.hpp"
#include "game/ai/Enemy.hpp"
#include "script/Script.hpp"

#include <algorithm>
#include <fstream>
#include <set>

#include <nlohmann/json.hpp>

namespace ou::edit {

std::vector<std::string> unitList(const cdc::BigfileSet& bigfile) {
    std::vector<std::string> out;
    const auto list = bigfile.read("\\tr8\\pc-w\\unitlist.txt"); // "<count>" then "levels\\l1\\l1_baldrs_hall" lines
    if (!list) return out;
    const std::string text(reinterpret_cast<const char*>(list->data()), list->size());
    bool first = true;
    for (size_t a = 0; a < text.size();) {
        size_t b = text.find_first_of("\r\n", a);
        if (b == std::string::npos) b = text.size();
        std::string line = text.substr(a, b - a);
        a = b + 1;
        if (line.empty()) continue;
        if (std::exchange(first, false)) continue; // the count
        if (const size_t s = line.rfind('\\'); s != std::string::npos) line = line.substr(s + 1);
        std::ranges::transform(line, line.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        out.push_back(std::move(line));
    }
    return out;
}

bool needsTriggerShape(const PlaceType& t) { return t.category == Category::Trigger; }

PlaceHow placeHow(const PlaceType& t, const std::string& unit) {
    PlaceHow h;
    if (t.category == Category::PlayerStart) {
        h.note = "the unit's spawn is its own player intro (game::findSpawn): move that one instead";
        return h;
    }
    if (t.category == Category::Trigger) { // a copy would carry the original's script (its doors, cameras): Duplicate does that
        h.mode = PlaceHow::Mode::Blank;
        h.note = std::string("a new trigger ") + (t.runtime == "plane" ? "plane" : "volume") +
                 " whose shape is a trigger override; no intro script: it fires Enter / Exit (planes: Cross) events only";
        return h;
    }
    if (const auto e = t.example.find(unit); e != t.example.end() && (t.withData || t.withScript)) {
        h.mode = PlaceHow::Mode::Copy, h.copyOf = e->second;
        h.note = "copies intro " + std::to_string(e->second) + " of this unit: its intro data and script" +
                 (t.links ? " (which name " + std::to_string(t.links) + " other instances; the copy drives the same ones)" : std::string());
        return h;
    }
    const std::string elsewhere = t.units.empty() ? std::string("no unit places one") : "only units with one (" + t.units.begin()->first + ", ...) can copy it";
    switch (t.category) {
    case Category::Enemy: h.mode = PlaceHow::Mode::Blank, h.note = "an enemy of this type (ai::Enemies::spawnIntro); no patrol path (intro data)"; return h;
    case Category::Checkpoint: h.mode = PlaceHow::Mode::Blank, h.note = "a checkpoint (game::loadUnitData by name)"; return h;
    case Category::Vehicle: h.mode = PlaceHow::Mode::Blank, h.note = "a motorcycle (game::loadUnitData by name)"; return h;
    case Category::Breakable: h.mode = PlaceHow::Mode::Blank, h.note = "a breakable (class-30 object physics)"; return h;
    case Category::Grapple: h.mode = PlaceHow::Mode::Blank, h.note = "a grapple target with the default throw range (no 0x404 intro data block)"; return h;
    case Category::Door:
    case Category::Switch:
        if (t.withScript) break; // their links are the intro script
        h.mode = PlaceHow::Mode::Blank, h.note = "the object with its clips; no intro script, so it drives nothing";
        return h;
    case Category::Pickup:
        if (t.withData) break; // reward index in the intro data
        h.mode = PlaceHow::Mode::Blank, h.note = "a pickup (game::pickupKind by name)";
        return h;
    case Category::Prop:
    case Category::Marker:
        if (t.withData || t.withScript) break;
        h.mode = PlaceHow::Mode::Blank, h.note = t.category == Category::Marker ? "a marker (no object)" : "the object's model; no intro data or script";
        return h;
    default: break;
    }
    h.note = "its intros carry " + std::string(t.withScript ? "an intro script" : "intro data") +
             " that lives in their own unit's DRM; an instance can only copy one of the same unit: " + elsewhere;
    return h;
}

namespace {
constexpr int kCacheVersion = 2; // bump when the classification or PlaceType changes

// The install the scan read: each archive's path, size and modification time.
std::string installKey(const cdc::BigfileSet& bigfile) {
    std::string k = std::to_string(kCacheVersion);
    for (const auto& a : bigfile.archives()) {
        std::error_code ec;
        const auto size = std::filesystem::file_size(a.path(), ec);
        const auto time = std::filesystem::last_write_time(a.path(), ec).time_since_epoch().count();
        k += "|" + a.path().string() + ":" + std::to_string(size) + ":" + std::to_string(time);
    }
    return k;
}

nlohmann::json typeJson(const PlaceType& t) {
    return {{"objectId", t.objectId}, {"name", t.name}, {"category", int(t.category)}, {"runtime", t.runtime}, {"units", t.units},
            {"total", t.total}, {"flags", t.flags}, {"withData", t.withData}, {"withScript", t.withScript}, {"links", t.links},
            {"example", t.example}};
}
PlaceType typeFrom(const nlohmann::json& j) {
    PlaceType t;
    t.objectId = j.at("objectId"), t.name = j.at("name"), t.category = Category(j.at("category").get<int>()), t.runtime = j.at("runtime");
    t.units = j.at("units").get<std::map<std::string, uint32_t>>(), t.total = j.at("total"), t.flags = j.at("flags");
    t.withData = j.at("withData"), t.withScript = j.at("withScript"), t.links = j.at("links");
    t.example = j.at("example").get<std::map<std::string, int32_t>>();
    return t;
}
nlohmann::json infoJson(const UnitInfo& i) {
    return {{"name", i.name}, {"bytes", i.bytes}, {"chapter", i.chapter}, {"chapterStart", i.chapterStart}, {"intros", i.intros},
            {"imfs", i.imfs}, {"lights", i.lights}, {"portals", i.portals}, {"objectTypes", i.objectTypes}, {"neighbours", i.neighbours}};
}
UnitInfo infoFrom(const nlohmann::json& j) {
    UnitInfo i;
    i.name = j.at("name"), i.bytes = j.at("bytes"), i.chapter = j.at("chapter"), i.chapterStart = j.at("chapterStart");
    i.intros = j.at("intros"), i.imfs = j.at("imfs"), i.lights = j.at("lights"), i.portals = j.at("portals");
    i.objectTypes = j.at("objectTypes"), i.neighbours = j.at("neighbours").get<std::vector<std::string>>();
    return i;
}
} // namespace

const UnitInfo* PlacementCatalog::unitInfo(const std::string& name) const {
    const auto it = std::ranges::lower_bound(infos_, name, {}, &UnitInfo::name);
    return it != infos_.end() && it->name == name ? &*it : nullptr;
}

void PlacementCatalog::start(const cdc::BigfileSet& bigfile, std::filesystem::path cacheFile) {
    if (bigfile_) return;
    bigfile_ = &bigfile;
    cacheFile_ = std::move(cacheFile), key_ = installKey(bigfile);
    if (!cacheFile_.empty()) try { // a finished scan of this install
            std::ifstream f(cacheFile_);
            if (f) {
                const auto j = nlohmann::json::parse(f);
                if (j.at("key") == key_) {
                    for (const auto& t : j.at("types")) types_.push_back(typeFrom(t));
                    errors_ = j.at("errors").get<std::vector<std::string>>();
                    for (const auto& i : j.at("infos")) infos_.push_back(infoFrom(i));
                    total_ = j.at("units").get<size_t>(), done_ = total_, cached_ = true, ++revision_;
                    return;
                }
            }
        } catch (const std::exception&) {
            types_.clear(), errors_.clear(), infos_.clear(); // unreadable: scan again
        }
    units_ = unitList(bigfile);
    total_ = units_.size();
    const auto list = bigfile.read("\\tr8\\pc-w\\objectlist.txt");
    names_ = list ? formats::parseObjectList({reinterpret_cast<const char*>(list->data()), list->size()}) : std::map<uint16_t, std::string>{};
    // a few units at a time (each read is independent: game::loadUnitData is what the streaming worker runs)
    const unsigned n = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u);
    for (unsigned i = 0; i < n; ++i) workers_.emplace_back([this](std::stop_token st) { work(st); });
}

void PlacementCatalog::stop() {
    for (auto& w : workers_) w.request_stop();
    workers_.clear(); // joins
}

void PlacementCatalog::work(std::stop_token st) {
    for (size_t next; !st.stop_requested() && (next = next_++) < units_.size();) {
        const std::string& unit = units_[next];
        UnitScan s;
        s.unit = unit;
        try {
            if (std::ranges::none_of(bigfile_->archives(), [&](const cdc::Bigfile& a) { return a.find("pc-w\\" + unit + ".drm").has_value(); })) {
                // listed in unitlist.txt, absent from this install
                const std::lock_guard l(m_);
                finished_.push_back(std::move(s));
                ++done_;
                continue;
            }
            const game::UnitData ud = game::loadUnitData(*bigfile_, unit);
            const auto u = formats::parseUnit(*ud.drm);
            UnitInfo info{unit};
            for (const auto& a : bigfile_->archives())
                if (const auto r = a.find("pc-w\\" + unit + ".drm")) info.bytes = std::max<uint64_t>(info.bytes, r->size);
            info.chapter = game::chapterOfUnit(unit), info.chapterStart = game::chapterIndex(unit) >= 0;
            std::set<uint16_t> ids;
            for (const auto& in : u.intros)
                if (!formats::isEditorUid(in.uniqueId)) ++info.intros, ids.insert(in.objectId);
            info.imfs = uint32_t(u.imfs.size()), info.lights = uint32_t(u.environment.lights.size()), info.portals = uint32_t(u.portals.size());
            info.objectTypes = uint32_t(ids.size());
            for (const auto& p : u.portals) info.neighbours.push_back(p.toUnit);
            std::ranges::sort(info.neighbours);
            info.neighbours.erase(std::unique(info.neighbours.begin(), info.neighbours.end()), info.neighbours.end());
            s.info = std::move(info);
            std::map<uint32_t, script::ScriptType> types; // the unit's script types by section id
            for (uint32_t i = 0; i < ud.drm->sections.size(); ++i)
                if (ud.drm->sections[i].type == cdc::SectionType::Script) try {
                        auto t = script::parseScriptType(*ud.drm, i);
                        types.emplace(ud.drm->sections[i].id, std::move(t));
                    } catch (const cdc::FormatError&) {}
            const auto type = [&](uint32_t id) -> const script::ScriptType* {
                const auto it = types.find(id);
                return it == types.end() ? nullptr : &it->second;
            };
            const auto has = [](const auto& v, int32_t uid, auto member) { return std::ranges::any_of(v, [&](const auto& e) { return e.*member == uid; }); };
            std::map<uint16_t, PlaceType> rows;
            for (const auto& in : u.intros) {
                if (formats::isEditorUid(in.uniqueId)) continue;
                const auto n = names_.find(in.objectId);
                const std::string name = in.objectId == formats::kMarkerObjectId ? "marker" : n != names_.end() ? n->second : "";
                if (name.empty()) continue;
                PlaceType& r = rows[in.objectId];
                r.objectId = in.objectId, r.name = name;
                ++r.units[unit], ++r.total;
                r.example.try_emplace(unit, in.uniqueId);
                r.withData += in.data.has_value(), r.withScript += in.scriptId != 0;
                ++s.flags[in.objectId][{in.flags[0], in.flags[1], in.flags[2], in.flags[3]}];
                // script::Runtime's kind (its rule: script::introKind); scriptless kindless intros make no script object
                const auto kind = name == "marker" ? std::nullopt : script::introKind(name, in.scriptId, type);
                const bool object = kind || in.scriptId || in.spline;
                if (object && r.runtime.empty())
                    r.runtime = kind == script::Kind::Volume ? "volume" : kind == script::Kind::Plane ? "plane"
                              : kind == script::Kind::Switch ? "switch" : kind == script::Kind::Door ? "door" : "scripted";
                if (const script::ScriptType* t = in.scriptId ? type(in.scriptId) : nullptr) {
                    std::set<int32_t> targets;
                    for (const auto& f : t->functions)
                        for (const int32_t x : script::functionTargets(*t, f)) targets.insert(x);
                    r.links = std::max(r.links, uint32_t(targets.size()));
                }
                std::optional<bool> known;
                {
                    const std::lock_guard l(m_);
                    if (const auto e = enemy_.find(name); e != enemy_.end()) known = e->second;
                }
                const bool isEnemy = known ? *known : n != names_.end() && game::ai::isEnemyObject(*bigfile_, name); // reads the object DRM
                if (!known) {
                    const std::lock_guard l(m_);
                    enemy_.emplace(name, isEnemy);
                }
                const Category c = isEnemy                                                                     ? Category::Enemy
                                   : name == "watervolume"                                                       ? Category::Water
                                   : has(ud.pickups, in.uniqueId, &game::Pickup::id) ||
                                             has(ud.weaponPickups, in.uniqueId, &game::WeaponPickup::id)       ? Category::Pickup
                                   : has(ud.checkpoints, in.uniqueId, &game::Checkpoint::id)                    ? Category::Checkpoint
                                   : has(ud.breakables, in.uniqueId, &game::UnitData::BreakableIntro::uid)      ? Category::Breakable
                                   : has(ud.grapples, in.uniqueId, &game::GrappleTarget::uid)                   ? Category::Grapple
                                   : has(ud.vehicles, in.uniqueId, &game::VehicleIntro::uid)                    ? Category::Vehicle
                                   : kind == script::Kind::Volume || kind == script::Kind::Plane                ? Category::Trigger
                                   : kind == script::Kind::Door                                                 ? Category::Door
                                   : kind == script::Kind::Switch                                               ? Category::Switch
                                   : name == "cinematic_object"                                                  ? Category::Cinematic
                                   : name == "player"                                                            ? Category::PlayerStart
                                   : in.objectId == formats::kMarkerObjectId                                     ? Category::Marker
                                   : object                                                                      ? Category::Scripted
                                                                                                                 : Category::Prop;
                ++s.categories[in.objectId][c];
            }
            for (auto& [id, r] : rows) s.rows.emplace_back(id, std::move(r));
        } catch (const std::exception& e) {
            s.error = unit + ": " + e.what();
        }
        const std::lock_guard l(m_); // with the count: poll's swap sees both or neither
        finished_.push_back(std::move(s));
        ++done_;
    }
}

bool PlacementCatalog::poll() {
    std::vector<UnitScan> got;
    bool complete = false; // every unit is in what this poll merges
    {
        const std::lock_guard l(m_);
        got.swap(finished_);
        complete = done_ == total_;
    }
    if (got.empty()) return false;
    for (auto& s : got) {
        if (!s.error.empty()) errors_.push_back(s.error);
        if (s.info) infos_.insert(std::ranges::upper_bound(infos_, s.info->name, {}, &UnitInfo::name), std::move(*s.info));
        for (auto& [id, r] : s.rows) {
            auto it = std::ranges::find(types_, id, &PlaceType::objectId);
            if (it == types_.end()) {
                types_.push_back(r);
                types_.back().units.clear(), types_.back().example.clear(), types_.back().total = 0;
                types_.back().withData = types_.back().withScript = types_.back().links = 0;
                it = types_.end() - 1;
            }
            for (const auto& [u, c] : r.units) it->units[u] += c;
            for (const auto& [u, x] : r.example) it->example.try_emplace(u, x);
            it->total += r.total, it->withData += r.withData, it->withScript += r.withScript;
            it->links = std::max(it->links, r.links);
            if (it->runtime.empty()) it->runtime = r.runtime;
        }
        for (const auto& [id, m] : s.flags)
            for (const auto& [f, c] : m) flags_[id][f] += c;
        for (const auto& [id, m] : s.categories)
            for (const auto& [k, c] : m) categories_[id][k] += c;
    }
    for (auto& t : types_) {
        if (const auto f = flags_.find(t.objectId); f != flags_.end())
            t.flags = std::ranges::max_element(f->second, {}, [](const auto& p) { return p.second; })->first;
        if (const auto c = categories_.find(t.objectId); c != categories_.end())
            t.category = std::ranges::max_element(c->second, {}, [](const auto& p) { return p.second; })->first;
    }
    std::ranges::sort(types_, {}, &PlaceType::name);
    ++revision_;
    if (complete && !cacheFile_.empty()) { // the whole scan: kept for the next session (a failed write only costs a rescan)
        nlohmann::json j = {{"key", key_}, {"units", total_}, {"errors", errors_}, {"types", nlohmann::json::array()}, {"infos", nlohmann::json::array()}};
        for (const auto& i : infos_) j["infos"].push_back(infoJson(i));
        for (const auto& t : types_) j["types"].push_back(typeJson(t));
        std::error_code ec;
        std::filesystem::create_directories(cacheFile_.parent_path(), ec);
        const auto tmp = cacheFile_.string() + ".tmp";
        if (std::ofstream f(tmp); f << j.dump()) f.close(), std::filesystem::rename(tmp, cacheFile_, ec);
    }
    return true;
}

void PlacementCatalog::wait() {
    while (!ready()) {
        poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    poll();
}

const PlaceType* PlacementCatalog::find(uint16_t objectId) const {
    const auto it = std::ranges::find(types_, objectId, &PlaceType::objectId);
    return it == types_.end() ? nullptr : &*it;
}

} // namespace ou::edit
