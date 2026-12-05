#include "edit/Project.hpp"

#include "game/EventGraph.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>
#include <optional>
#include <sstream>

namespace ou::edit {

namespace fs = std::filesystem;

// ---- keys ----------------------------------------------------------------------------------------------------------

const char* kindName(Kind k) {
    switch (k) {
    case Kind::Intro: return "intro";
    case Kind::Imf: return "imf";
    case Kind::Light: return "light";
    case Kind::Portal: return "portal";
    }
    return "?";
}

std::string Key::local() const { return std::string(kindName(kind)) + ":" + std::to_string(id); }

std::optional<Key> Key::parseLocal(std::string unit, std::string_view local) {
    const size_t colon = local.find(':');
    if (colon == std::string_view::npos) return std::nullopt;
    for (const Kind k : {Kind::Intro, Kind::Imf, Kind::Light, Kind::Portal})
        if (local.substr(0, colon) == kindName(k)) {
            const std::string digits(local.substr(colon + 1));
            size_t used = 0;
            try {
                const int64_t id = std::stoll(digits, &used);
                if (used == digits.size()) return Key{std::move(unit), k, id};
            } catch (const std::exception&) {
            }
            return std::nullopt;
        }
    return std::nullopt;
}

// ---- migration -----------------------------------------------------------------------------------------------------

void migrate(json& doc, const char* field, int target, const Migrations& steps) {
    int v = doc.contains(field) && doc[field].is_number_integer() ? doc[field].get<int>() : 0;
    if (v > target)
        throw ProjectError(std::string(field) + " " + std::to_string(v) + ": written by a newer editor (this one reads up to " + std::to_string(target) +
                           "); not opened, the file is left unchanged");
    while (v < target) {
        const auto step = steps.find(v);
        if (step == steps.end()) throw ProjectError(std::string(field) + " " + std::to_string(v) + ": no migration to " + std::to_string(v + 1));
        step->second(doc);
        doc[field] = ++v;
    }
}

// The format history. Version 0 = files from before the editor stamped one: a project.json without "version" and level
// documents without "editorVersion" (engine override documents as ou-game reads them from a project's levels/,
// formats::loadOverrides, written by hand or by another tool). Add a step here for every format change; never edit one.
const Migrations& projectMigrations() {
    static const Migrations steps{
        {0, [](json& j) { // fill what version 1 always has
             if (!j.contains("name") || !j["name"].is_string()) j["name"] = "Untitled";
             if (!j.contains("gameDir") || !j["gameDir"].is_string()) j["gameDir"] = "";
             if (!j.contains("settings") || !j["settings"].is_object()) j["settings"] = json::object();
         }},
        {1, [](json& j) { // 2: free-text details (Project Settings)
             for (const char* k : {"description", "author", "notes"})
                 if (!j.contains(k) || !j[k].is_string()) j[k] = "";
         }},
    };
    return steps;
}

const Migrations& documentMigrations() {
    // 0 -> 1: an engine-only document is a version-1 document with empty editor sections: nothing to change.
    static const Migrations steps{{0, [](json&) {}}};
    return steps;
}

const Migrations& animationMigrations() {
    // Version 1 is the first: a later one adds its step n -> n + 1 here (the engine reader refuses newer documents).
    static const Migrations steps{};
    return steps;
}

// ---- document ------------------------------------------------------------------------------------------------------

Document::Document(std::string unit) : unit_(std::move(unit)), data_(json::object()) {
    for (const auto& s : kSections) data_[s.name] = json::object();
}

json Document::get(std::string_view section, std::string_view key) const {
    const auto& s = this->section(section);
    const auto it = s.find(std::string(key));
    return it == s.end() ? json() : *it;
}

void Document::set(std::string_view section, std::string_view key, json value) {
    json& s = data_.at(std::string(section));
    if (value.is_null()) s.erase(std::string(key));
    else s[std::string(key)] = std::move(value);
}

const json& Document::section(std::string_view s) const { return data_.at(std::string(s)); }

bool Document::empty() const {
    return std::ranges::all_of(kSections, [&](const Section& s) { return data_.at(s.name).empty(); });
}

size_t Document::records() const {
    size_t n = 0;
    for (const auto& s : kSections) n += data_.at(s.name).size();
    return n;
}

json Document::enginePart() const {
    json j = {{"schema", "ou-unit-overrides"}, {"version", formats::kOverridesVersion}, {"unit", unit_}};
    for (const auto& [s, kind, engine] : kSections) {
        if (!engine || data_.at(s).empty()) continue;
        if (kind == Section::Kind::Keyed) {
            j[s] = data_.at(s);
            continue;
        }
        std::vector<const json*> records; // uid order (the keys are decimal strings: sort numerically)
        for (const auto& [k, v] : data_.at(s).items()) records.push_back(&v);
        std::ranges::sort(records, {}, [](const json* r) { return r->value("uid", 0); });
        json& a = j[s] = json::array();
        for (const json* r : records) a.push_back(*r);
    }
    return j;
}

formats::UnitOverrides Document::overrides() const { return formats::overridesFromJson(enginePart().dump()).second; }

std::string Document::toJson() const {
    json j = enginePart();
    j["editorVersion"] = kVersion;
    for (const auto& s : kSections)
        if (!s.engine && !data_.at(s.name).empty()) j[s.name] = data_.at(s.name);
    return j.dump(2) + "\n";
}

Document Document::fromJson(std::string_view text, const Migrations& steps) {
    json j;
    try {
        j = json::parse(text);
    } catch (const json::exception& e) {
        throw ProjectError(std::string("document: ") + e.what());
    }
    if (!j.is_object()) throw ProjectError("document: not an object");
    migrate(j, "editorVersion", kVersion, steps);
    std::string unit;
    try {
        unit = formats::overridesFromJson(j.dump()).first; // the engine part must be what the engine reads
    } catch (const cdc::FormatError& e) {
        throw ProjectError(std::string("document: ") + e.what());
    }
    Document d(unit);
    for (const auto& [s, kind, engine] : kSections)
        if (kind == Section::Kind::Keyed) {
            if (j.contains(s) && j[s].is_object()) d.data_[s] = j[s];
        } else if (j.contains(s)) {
            for (const auto& r : j[s]) d.data_[s][std::to_string(r.at("uid").get<int32_t>())] = r;
        }
    return d;
}

std::vector<std::string> Document::validate(const formats::Unit& original) const {
    formats::UnitOverrides o;
    try {
        o = overrides();
    } catch (const cdc::FormatError& e) {
        return {unit_ + ": " + e.what()};
    }
    formats::Unit copy = original;
    auto skipped = formats::applyOverrides(copy, o);
    for (auto& s : skipped) s = unit_ + ": " + s;
    return skipped;
}

// ---- files ---------------------------------------------------------------------------------------------------------

namespace {
void fsyncPath(const fs::path& p, int flags) {
    const int fd = ::open(p.c_str(), flags);
    if (fd < 0) throw ProjectError(p.string() + ": cannot open for fsync");
    const int r = ::fsync(fd);
    ::close(fd);
    if (r != 0) throw ProjectError(p.string() + ": fsync failed");
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw ProjectError(p.string() + ": cannot read");
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

// "<unit>.graph.json" -> unit (an event graph file), nullopt for other files
std::optional<std::string> graphUnit(const fs::path& p) {
    const fs::path stem = p.stem();
    if (stem.extension() != ".graph") return std::nullopt;
    return stem.stem().string();
}

json readGraph(const fs::path& p, const std::string& unit) {
    try {
        json j = json::parse(readFile(p));
        if (game::graph::fromJson(j).unit != unit) throw ProjectError("names another unit than " + unit);
        return j;
    } catch (const std::exception& e) { // json, graph or ProjectError: the whole file is refused
        throw ProjectError(p.string() + ": " + e.what());
    }
}

// animations/<object>.json parsed and migrated; the object name is the file's.
json readAnim(const fs::path& p, const Migrations& steps) {
    try {
        json j = json::parse(readFile(p));
        migrate(j, "version", anim::kAnimOverridesVersion, steps);
        std::string object;
        anim::readObjectAnimEdits(j.dump(), &object); // malformed documents are refused at open
        if (object != p.stem().string()) throw ProjectError("names another object than " + p.stem().string());
        return j;
    } catch (const std::exception& e) {
        throw ProjectError(p.string() + ": " + e.what());
    }
}

// An autosave newer than its saved file by time (save() removes the autosaves: one written in the save's clock tick
// counts) and by content, or one without a saved file.
bool newerAutosave(const fs::path& autosave, const fs::path& saved) {
    if (!fs::exists(autosave)) return false;
    return !fs::exists(saved) || (fs::last_write_time(autosave) >= fs::last_write_time(saved) && readFile(autosave) != readFile(saved));
}

// a inside b (both made absolute, symlinks resolved where they exist)
bool inside(const fs::path& a, const fs::path& b) {
    if (b.empty()) return false;
    const auto ca = fs::weakly_canonical(a), cb = fs::weakly_canonical(b);
    auto i = ca.begin();
    for (auto j = cb.begin(); j != cb.end(); ++j, ++i)
        if (i == ca.end() || *i != *j) return false;
    return true;
}

json projectJson(const std::string& name, const Project::Details& d, const fs::path& gameDir, const json& settings) {
    return {{"schema", "ou-editor-project"}, {"version", Project::kVersion}, {"name", name}, {"description", d.description},
            {"author", d.author}, {"notes", d.notes}, {"gameDir", gameDir.string()}, {"settings", settings}};
}
Project::Details detailsOf(const json& j) { return {j.value("description", ""), j.value("author", ""), j.value("notes", "")}; }

// `field` of the JSON file at `path`; 0 when there is no such file or it does not parse (save replaces those).
int versionOnDisk(const fs::path& path, const char* field) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return 0;
    const json j = json::parse(readFile(path), nullptr, false);
    return j.is_object() && j.contains(field) && j[field].is_number_integer() ? j[field].get<int>() : 0;
}

// project.json parsed, checked and migrated; `version`: its own before migration.
json readProjectJson(const fs::path& dir, const Migrations& steps, int* version = nullptr) {
    json j;
    try {
        j = json::parse(readFile(dir / "project.json"));
    } catch (const json::exception& e) {
        throw ProjectError((dir / "project.json").string() + ": " + e.what());
    }
    if (!j.is_object() || j.value("schema", "") != "ou-editor-project") throw ProjectError((dir / "project.json").string() + ": not an editor project");
    if (version) *version = j.contains("version") && j["version"].is_number_integer() ? j["version"].get<int>() : 0;
    migrate(j, "version", Project::kVersion, steps);
    return j;
}
} // namespace

std::string newProjectProblem(const fs::path& dir, const fs::path& gameDir) {
    if (gameDir.empty()) return "The game directory is unknown: set it in the launcher's Game page or pass --game-dir.";
    if (dir.empty()) return "Choose the project's directory (it is made when missing).";
    if (!dir.is_absolute()) return "Use an absolute path.";
    std::error_code ec;
    if (inside(dir, gameDir)) return "A project may not live inside the game directory (" + gameDir.string() + ").";
    if (fs::exists(dir / "project.json", ec)) return "This directory already holds a project: open it instead.";
    if (fs::exists(dir, ec) && !fs::is_directory(dir, ec)) return "This path is a file.";
    return "";
}

std::string openProjectProblem(const fs::path& dir) {
    if (dir.empty()) return "Choose the project's directory.";
    std::error_code ec;
    if (!fs::exists(dir / "project.json", ec)) return "No project.json in this directory.";
    return "";
}

void writeAtomic(const fs::path& path, std::string_view text) {
    const fs::path tmp = path.string() + ".tmp";
    {
        const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd < 0) throw ProjectError(tmp.string() + ": cannot create");
        size_t done = 0;
        while (done < text.size()) {
            const ssize_t n = ::write(fd, text.data() + done, text.size() - done);
            if (n <= 0) {
                ::close(fd);
                throw ProjectError(tmp.string() + ": write failed");
            }
            done += size_t(n);
        }
        const bool ok = ::fsync(fd) == 0;
        ::close(fd);
        if (!ok) throw ProjectError(tmp.string() + ": fsync failed");
    }
    // Read back what reached the disk before it replaces anything.
    if (readFile(tmp) != text) {
        std::error_code rm;
        fs::remove(tmp, rm);
        throw ProjectError(tmp.string() + ": read-back differs from what was written (not saved)");
    }
    std::error_code ec;
    if (fs::exists(path)) fs::copy_file(path, path.string() + ".bak", fs::copy_options::overwrite_existing, ec);
    if (ec) throw ProjectError(path.string() + ".bak: " + ec.message());
    fs::rename(tmp, path, ec);
    if (ec) throw ProjectError(path.string() + ": " + ec.message());
    fsyncPath(path.parent_path().empty() ? fs::path(".") : path.parent_path(), O_RDONLY | O_DIRECTORY);
}

// ---- project -------------------------------------------------------------------------------------------------------

Project Project::create(const fs::path& dir, std::string name, const fs::path& gameDir, const fs::path& templateDir) {
    if (inside(dir, gameDir)) throw ProjectError(dir.string() + ": a project may not live inside the game directory");
    if (fs::exists(dir / "project.json")) throw ProjectError(dir.string() + ": already holds a project");
    std::optional<Project> tmpl;
    if (!templateDir.empty()) {
        if (inside(dir, templateDir) || inside(templateDir, dir)) throw ProjectError(dir.string() + ": the template project may not contain it, nor lie in it");
        tmpl.emplace(open(templateDir)); // refused when malformed, before anything is made
    }
    for (const char* sub : {"levels", "assets", "generated", ".autosave", ".cache"}) fs::create_directories(dir / sub);
    Project p;
    p.dir_ = fs::absolute(dir), p.name_ = std::move(name), p.gameDir_ = gameDir, p.openedVersion_ = kVersion;
    if (tmpl) { // the saved files only: no autosaves, cache or screenshots
        for (const char* sub : {"levels", "assets", "generated", "variants", "animations"})
            if (fs::is_directory(tmpl->dir() / sub))
                fs::copy(tmpl->dir() / sub, p.dir_ / sub, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
        p.settings_ = tmpl->settings();
    }
    writeAtomic(p.dir_ / "project.json", projectJson(p.name_, p.details_, p.gameDir_, p.settings_).dump(2) + "\n");
    return tmpl ? open(p.dir_) : p;
}

Project::Info Project::info(const fs::path& dir, const Migrations& projectSteps) {
    int version = 0;
    const json j = readProjectJson(dir, projectSteps, &version);
    const auto d = detailsOf(j);
    Info i{j.value("name", std::string()), d.description, d.author, j.value("gameDir", std::string()), json::object(), version};
    if (j.contains("settings") && j["settings"].is_object()) i.settings = j["settings"];
    return i;
}

Project Project::open(const fs::path& dir, const Migrations& projectSteps, const Migrations& documentSteps, const Migrations& animationSteps) {
    Project p;
    const json j = readProjectJson(dir, projectSteps, &p.openedVersion_);
    p.dir_ = fs::absolute(dir);
    p.name_ = j.value("name", std::string());
    p.details_ = detailsOf(j);
    p.gameDir_ = j.value("gameDir", std::string());
    if (j.contains("settings") && j["settings"].is_object()) p.settings_ = j["settings"];
    if (fs::is_directory(dir / "levels"))
        for (const auto& e : fs::directory_iterator(dir / "levels")) {
            if (!e.is_regular_file() || e.path().extension() != ".json") continue; // .tmp / .bak left by a crash: ignored
            if (const auto unit = graphUnit(e.path())) { // <unit>.graph.json
                p.graphs_[*unit] = readGraph(e.path(), *unit);
                continue;
            }
            Document d;
            try {
                d = Document::fromJson(readFile(e.path()), documentSteps);
            } catch (const ProjectError& err) {
                throw ProjectError(e.path().string() + ": " + err.what());
            }
            if (d.unit() != e.path().stem().string()) throw ProjectError(e.path().string() + ": unit '" + d.unit() + "' does not match the file name");
            p.documents_.emplace(d.unit(), std::move(d));
        }
    if (fs::is_directory(dir / "animations"))
        for (const auto& e : fs::directory_iterator(dir / "animations"))
            if (e.is_regular_file() && e.path().extension() == ".json") p.anims_[e.path().stem().string()] = readAnim(e.path(), animationSteps);
    return p;
}

Document& Project::document(const std::string& unit) { return documents_.try_emplace(unit, unit).first->second; }

const Document* Project::find(const std::string& unit) const {
    const auto it = documents_.find(unit);
    return it == documents_.end() ? nullptr : &it->second;
}

void Project::save(const std::function<std::optional<formats::Unit>(const std::string&)>& original) {
    std::vector<std::string> problems;
    for (const auto& [unit, d] : documents_) {
        if (original) {
            if (const auto u = original(unit)) {
                for (auto& p : d.validate(*u)) problems.push_back(std::move(p));
                continue;
            }
            if (!d.empty()) problems.push_back(unit + ": not a unit of the game data");
            continue;
        }
        try {
            (void)d.overrides();
        } catch (const cdc::FormatError& e) {
            problems.push_back(unit + ": " + e.what());
        }
    }
    for (const auto& [unit, g] : graphs_) {
        try {
            if (game::graph::fromJson(g).unit != unit) problems.push_back(unit + ".graph.json: names another unit");
        } catch (const std::exception& e) {
            problems.push_back(unit + ".graph.json: " + e.what());
        }
    }
    for (const auto& [object, a] : anims_) {
        try {
            std::string named;
            const auto edits = anim::readObjectAnimEdits(a.dump(), &named);
            if (named != object) problems.push_back("animations/" + object + ".json: names another object");
            for (const auto& c : edits.clips) anim::encodeClip(c.clip); // what the engine will encode: refused here, not when a world loads it
        } catch (const std::exception& e) {
            problems.push_back("animations/" + object + ".json: " + e.what());
        }
        if (const auto v = versionOnDisk(dir_ / "animations" / (object + ".json"), "version"); v > anim::kAnimOverridesVersion)
            problems.push_back("animations/" + object + ".json: written by a newer editor (version " + std::to_string(v) + "), left unchanged");
    }
    // A file a newer editor wrote since this project was opened is never overwritten (its data would be lost).
    if (const auto v = versionOnDisk(dir_ / "project.json", "version"); v > kVersion)
        problems.push_back("project.json: written by a newer editor (version " + std::to_string(v) + "), left unchanged");
    for (const auto& [unit, d] : documents_)
        if (const auto v = versionOnDisk(dir_ / "levels" / (unit + ".json"), "editorVersion"); v > Document::kVersion)
            problems.push_back("levels/" + unit + ".json: written by a newer editor (editorVersion " + std::to_string(v) + "), left unchanged");
    if (!problems.empty()) {
        std::string all = "not saved:";
        for (const auto& p : problems) all += "\n  " + p;
        throw ProjectError(all);
    }
    fs::create_directories(dir_ / "levels");
    writeAtomic(dir_ / "project.json", projectJson(name_, details_, gameDir_, settings_).dump(2) + "\n");
    for (const auto& [unit, d] : documents_) {
        const fs::path file = dir_ / "levels" / (unit + ".json");
        if (d.empty() && !fs::exists(file)) continue;
        writeAtomic(file, d.toJson());
    }
    for (const auto& [unit, g] : graphs_) writeAtomic(dir_ / "levels" / (unit + ".graph.json"), g.dump(2) + "\n");
    std::error_code ec;
    for (const auto& unit : removedGraphs_)
        if (!graphs_.contains(unit)) fs::remove(dir_ / "levels" / (unit + ".graph.json"), ec);
    removedGraphs_.clear();
    if (!anims_.empty()) fs::create_directories(dir_ / "animations");
    for (const auto& [object, a] : anims_) writeAtomic(dir_ / "animations" / (object + ".json"), a.dump(2) + "\n");
    for (const auto& object : removedAnims_)
        if (!anims_.contains(object)) fs::remove(dir_ / "animations" / (object + ".json"), ec);
    removedAnims_.clear();
    for (const auto& [object, a] : anims_) fs::remove(dir_ / ".autosave" / "animations" / (object + ".json"), ec);
    for (const auto& [unit, d] : documents_) fs::remove(dir_ / ".autosave" / (unit + ".json"), ec);
    for (const auto& [unit, g] : graphs_) fs::remove(dir_ / ".autosave" / (unit + ".graph.json"), ec);
}

void Project::saveAs(const fs::path& dir, const fs::path& gameDir,
                     const std::function<std::optional<formats::Unit>(const std::string&)>& original) {
    if (const auto why = newProjectProblem(dir, gameDir); !why.empty()) throw ProjectError(dir.string() + ": " + why);
    if (inside(dir, dir_)) throw ProjectError(dir.string() + ": inside the project itself");
    const fs::path old = dir_;
    fs::create_directories(dir);
    for (const char* sub : {"levels", "assets", "generated", "variants", "screenshots", "animations"})
        if (fs::is_directory(old / sub)) fs::copy(old / sub, dir / sub, fs::copy_options::recursive | fs::copy_options::overwrite_existing);
    dir_ = fs::absolute(dir).lexically_normal();
    try {
        save(original); // the in-memory state (unsaved edits too) over the copies
    } catch (...) {
        dir_ = old; // still the old project; the copies stay for the user to remove
        throw;
    }
}

void Project::autosave() const {
    fs::create_directories(dir_ / ".autosave");
    for (const auto& [unit, d] : documents_)
        if (!d.empty() || fs::exists(dir_ / "levels" / (unit + ".json"))) writeAtomic(dir_ / ".autosave" / (unit + ".json"), d.toJson());
    for (const auto& [unit, g] : graphs_) writeAtomic(dir_ / ".autosave" / (unit + ".graph.json"), g.dump(2) + "\n");
    if (!anims_.empty()) fs::create_directories(dir_ / ".autosave" / "animations");
    for (const auto& [object, a] : anims_) writeAtomic(dir_ / ".autosave" / "animations" / (object + ".json"), a.dump(2) + "\n");
}

std::vector<std::string> Project::recoverable() const {
    std::vector<std::string> out;
    if (!fs::is_directory(dir_ / ".autosave")) return out;
    for (const auto& e : fs::directory_iterator(dir_ / ".autosave")) {
        if (!e.is_regular_file() || e.path().extension() != ".json") continue;
        if (newerAutosave(e.path(), dir_ / "levels" / e.path().filename()))
            out.push_back(graphUnit(e.path()).value_or(e.path().stem().string()));
    }
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir_ / ".autosave" / "animations", ec))
        if (e.is_regular_file() && e.path().extension() == ".json" && newerAutosave(e.path(), dir_ / "animations" / e.path().filename()))
            out.push_back("animations/" + e.path().stem().string());
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end()); // a document and a graph of one unit
    return out;
}

void Project::discardAutosaves() {
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir_ / ".autosave", ec))
        if (e.path().extension() == ".json") fs::remove(e.path(), ec);
    fs::remove_all(dir_ / ".autosave" / "animations", ec);
}

void Project::recover(const std::string& unit) {
    if (unit.starts_with("animations/")) { // an object's animation edits
        const std::string object = unit.substr(11);
        const fs::path a = dir_ / ".autosave" / "animations" / (object + ".json");
        if (!newerAutosave(a, dir_ / "animations" / (object + ".json"))) throw ProjectError(unit + ": no newer autosave");
        anims_[object] = readAnim(a, animationMigrations()), ++animsVersion_;
        return;
    }
    const fs::path doc = dir_ / ".autosave" / (unit + ".json"), graph = dir_ / ".autosave" / (unit + ".graph.json");
    const bool docNewer = newerAutosave(doc, dir_ / "levels" / (unit + ".json"));
    const bool graphNewer = newerAutosave(graph, dir_ / "levels" / (unit + ".graph.json"));
    if (!docNewer && !graphNewer) throw ProjectError(unit + ": no newer autosave");
    if (docNewer) {
        Document d = Document::fromJson(readFile(doc));
        if (d.unit() != unit) throw ProjectError(unit + ": autosave names unit '" + d.unit() + "'");
        documents_.insert_or_assign(unit, std::move(d));
    }
    if (graphNewer) graphs_[unit] = readGraph(graph, unit), ++graphsVersion_;
}

json Project::graph(const std::string& unit) const {
    const auto it = graphs_.find(unit);
    return it == graphs_.end() ? json() : it->second;
}

json Project::anim(const std::string& object) const {
    const auto it = anims_.find(object);
    return it == anims_.end() ? json() : it->second;
}

void Project::setAnim(const std::string& object, json doc) {
    if (doc.is_null()) anims_.erase(object), removedAnims_.insert(object);
    else anims_[object] = std::move(doc);
    ++animsVersion_;
}

anim::AnimOverrideSet Project::animSet() const {
    anim::AnimOverrideSet set;
    for (const auto& [object, a] : anims_) set[object] = anim::readObjectAnimEdits(a.dump());
    return set;
}

void Project::setGraph(const std::string& unit, json graph) {
    if (graph.is_null()) graphs_.erase(unit), removedGraphs_.insert(unit);
    else graphs_[unit] = std::move(graph);
    ++graphsVersion_;
}

std::map<std::string, formats::UnitOverrides> Project::overrides() const {
    std::map<std::string, formats::UnitOverrides> out;
    for (const auto& [unit, d] : documents_) {
        auto& o = out[unit] = d.overrides();
        for (auto& m : o.meshes) // as formats::loadOverrides resolves them: against the project root
            if (fs::path(m.asset).is_relative()) m.asset = (dir_ / m.asset).lexically_normal().string();
    }
    return out;
}

int32_t Project::allocateMeshUid(const std::string& unit) const {
    int32_t next = 1;
    if (const auto it = documents_.find(unit); it != documents_.end())
        for (const auto& [k, r] : it->second.section("meshes").items()) next = std::max(next, r.value("uid", 0) + 1);
    return next;
}

int32_t Project::allocateUid() const {
    int32_t next = 1;
    for (const auto& [unit, d] : documents_)
        for (const auto& [k, r] : d.section("added").items())
            if (const int32_t uid = r.value("uid", 0); formats::isEditorUid(uid)) next = std::max(next, (uid & 0x00FFFFFF) + 1);
    if (next > 0x00FFFFFF) throw ProjectError("editor uid range exhausted");
    return formats::editorUid(next);
}

} // namespace ou::edit
