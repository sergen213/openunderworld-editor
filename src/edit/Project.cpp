#include "edit/Project.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>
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
    if (v > target) throw ProjectError(std::string(field) + " " + std::to_string(v) + " is newer than this editor reads (" + std::to_string(target) + ")");
    while (v < target) {
        const auto step = steps.find(v);
        if (step == steps.end()) throw ProjectError(std::string(field) + " " + std::to_string(v) + ": no migration to " + std::to_string(v + 1));
        step->second(doc);
        doc[field] = ++v;
    }
}

// ---- document ------------------------------------------------------------------------------------------------------

Document::Document(std::string unit) : unit_(std::move(unit)), data_(json::object()) {
    for (const char* s : kSections) data_[s] = json::object();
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
    return std::ranges::all_of(kSections, [&](const char* s) { return data_.at(s).empty(); });
}

json Document::enginePart() const {
    json j = {{"schema", "ou-unit-overrides"}, {"version", formats::kOverridesVersion}, {"unit", unit_}};
    for (const char* s : {"intros", "imfs", "lights", "environment", "water", "triggers"})
        if (!data_.at(s).empty()) j[s] = data_.at(s);
    for (const char* s : {"added", "meshes"})
        if (!data_.at(s).empty()) { // uid order (the keys are decimal strings: sort numerically)
            std::vector<const json*> added;
            for (const auto& [k, v] : data_.at(s).items()) added.push_back(&v);
            std::ranges::sort(added, {}, [](const json* r) { return r->value("uid", 0); });
            json& a = j[s] = json::array();
            for (const json* r : added) a.push_back(*r);
        }
    return j;
}

formats::UnitOverrides Document::overrides() const { return formats::overridesFromJson(enginePart().dump()).second; }

std::string Document::toJson() const {
    json j = enginePart();
    j["editorVersion"] = kVersion;
    if (!data_.at("editor").empty()) j["editor"] = data_.at("editor");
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
    for (const char* s : {"intros", "imfs", "lights", "environment", "water", "triggers", "editor"})
        if (j.contains(s) && j[s].is_object()) d.data_[s] = j[s];
    for (const char* s : {"added", "meshes"})
        if (j.contains(s))
            for (const auto& r : j[s]) d.data_[s][std::to_string(r.at("uid").get<int32_t>())] = r;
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

// a inside b (both made absolute, symlinks resolved where they exist)
bool inside(const fs::path& a, const fs::path& b) {
    if (b.empty()) return false;
    const auto ca = fs::weakly_canonical(a), cb = fs::weakly_canonical(b);
    auto i = ca.begin();
    for (auto j = cb.begin(); j != cb.end(); ++j, ++i)
        if (i == ca.end() || *i != *j) return false;
    return true;
}

json projectJson(const std::string& name, const fs::path& gameDir, const json& settings) {
    return {{"schema", "ou-editor-project"}, {"version", Project::kVersion}, {"name", name}, {"gameDir", gameDir.string()}, {"settings", settings}};
}
} // namespace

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
    std::error_code ec;
    if (fs::exists(path)) fs::copy_file(path, path.string() + ".bak", fs::copy_options::overwrite_existing, ec);
    if (ec) throw ProjectError(path.string() + ".bak: " + ec.message());
    fs::rename(tmp, path, ec);
    if (ec) throw ProjectError(path.string() + ": " + ec.message());
    fsyncPath(path.parent_path().empty() ? fs::path(".") : path.parent_path(), O_RDONLY | O_DIRECTORY);
}

// ---- project -------------------------------------------------------------------------------------------------------

Project Project::create(const fs::path& dir, std::string name, const fs::path& gameDir) {
    if (inside(dir, gameDir)) throw ProjectError(dir.string() + ": a project may not live inside the game directory");
    if (fs::exists(dir / "project.json")) throw ProjectError(dir.string() + ": already holds a project");
    for (const char* sub : {"levels", "assets", "generated", ".autosave", ".cache"}) fs::create_directories(dir / sub);
    Project p;
    p.dir_ = fs::absolute(dir), p.name_ = std::move(name), p.gameDir_ = gameDir;
    writeAtomic(p.dir_ / "project.json", projectJson(p.name_, p.gameDir_, p.settings_).dump(2) + "\n");
    return p;
}

Project Project::open(const fs::path& dir, const Migrations& projectSteps, const Migrations& documentSteps) {
    json j;
    try {
        j = json::parse(readFile(dir / "project.json"));
    } catch (const json::exception& e) {
        throw ProjectError((dir / "project.json").string() + ": " + e.what());
    }
    if (!j.is_object() || j.value("schema", "") != "ou-editor-project") throw ProjectError((dir / "project.json").string() + ": not an editor project");
    migrate(j, "version", kVersion, projectSteps);
    Project p;
    p.dir_ = fs::absolute(dir);
    p.name_ = j.value("name", std::string());
    p.gameDir_ = j.value("gameDir", std::string());
    if (j.contains("settings") && j["settings"].is_object()) p.settings_ = j["settings"];
    if (fs::is_directory(dir / "levels"))
        for (const auto& e : fs::directory_iterator(dir / "levels")) {
            if (!e.is_regular_file() || e.path().extension() != ".json") continue; // .tmp / .bak left by a crash: ignored
            Document d;
            try {
                d = Document::fromJson(readFile(e.path()), documentSteps);
            } catch (const ProjectError& err) {
                throw ProjectError(e.path().string() + ": " + err.what());
            }
            if (d.unit() != e.path().stem().string()) throw ProjectError(e.path().string() + ": unit '" + d.unit() + "' does not match the file name");
            p.documents_.emplace(d.unit(), std::move(d));
        }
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
    if (!problems.empty()) {
        std::string all = "not saved:";
        for (const auto& p : problems) all += "\n  " + p;
        throw ProjectError(all);
    }
    fs::create_directories(dir_ / "levels");
    writeAtomic(dir_ / "project.json", projectJson(name_, gameDir_, settings_).dump(2) + "\n");
    for (const auto& [unit, d] : documents_) {
        const fs::path file = dir_ / "levels" / (unit + ".json");
        if (d.empty() && !fs::exists(file)) continue;
        writeAtomic(file, d.toJson());
    }
    std::error_code ec;
    for (const auto& [unit, d] : documents_) fs::remove(dir_ / ".autosave" / (unit + ".json"), ec);
}

void Project::autosave() const {
    fs::create_directories(dir_ / ".autosave");
    for (const auto& [unit, d] : documents_)
        if (!d.empty() || fs::exists(dir_ / "levels" / (unit + ".json"))) writeAtomic(dir_ / ".autosave" / (unit + ".json"), d.toJson());
}

std::vector<std::string> Project::recoverable() const {
    std::vector<std::string> out;
    if (!fs::is_directory(dir_ / ".autosave")) return out;
    for (const auto& e : fs::directory_iterator(dir_ / ".autosave")) {
        if (!e.is_regular_file() || e.path().extension() != ".json") continue;
        const fs::path saved = dir_ / "levels" / e.path().filename();
        // Newer by time (save() removes the autosaves: one written in the save's clock tick counts) and by content.
        if (!fs::exists(saved) || (fs::last_write_time(e.path()) >= fs::last_write_time(saved) && readFile(e.path()) != readFile(saved)))
            out.push_back(e.path().stem().string());
    }
    std::ranges::sort(out);
    return out;
}

void Project::recover(const std::string& unit) {
    Document d = Document::fromJson(readFile(dir_ / ".autosave" / (unit + ".json")));
    if (d.unit() != unit) throw ProjectError(unit + ": autosave names unit '" + d.unit() + "'");
    documents_.insert_or_assign(unit, std::move(d));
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
