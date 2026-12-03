#include "edit/LevelFiles.hpp"

#include <fstream>
#include <set>

namespace ou::edit {
namespace {

json vec3(const float* v) { return {v[0], v[1], v[2]}; }

std::string slurp(const std::filesystem::path& p) {
    std::ifstream f(p);
    return {std::istreambuf_iterator<char>(f), {}};
}

} // namespace

json levelFile(const Commands& c, const Project& p, const std::string& unit, const std::string& name) {
    const Document* d = p.find(unit);
    json resolved = json::array();
    if (const auto u = c.effectiveUnit(unit))
        for (const auto& in : u->intros)
            resolved.push_back({{"uid", in.uniqueId}, {"objectId", in.objectId}, {"position", vec3(in.position)}, {"rotation", vec3(in.rotation)},
                                {"scale", in.scaled() ? vec3(in.scale) : json{1, 1, 1}}, {"flags", std::vector<int>(std::begin(in.flags), std::end(in.flags))},
                                {"scriptId", in.scriptId}, {"data", in.data.has_value()}, {"editor", formats::isEditorUid(in.uniqueId)}});
    return {{"schema", "ou-level"}, {"version", 1}, {"unit", unit}, {"name", name},
            {"document", json::parse(d ? d->toJson() : Document(unit).toJson())}, {"resolved", std::move(resolved)}};
}

ImportedLevel readLevelFile(const Project& p, const std::string& text) {
    json j;
    try {
        j = json::parse(text);
    } catch (const json::exception& e) {
        throw ProjectError(std::string("level file: ") + e.what());
    }
    if (!j.is_object() || j.value("schema", "") != "ou-level") throw ProjectError("not an OpenUnderworld level file (schema ou-level)");
    if (j.value("version", 0) != 1) throw ProjectError("level file version " + j.value("version", json()).dump() + " is not supported");
    if (!j.contains("unit") || !j["unit"].is_string() || !j.contains("document")) throw ProjectError("level file: no unit / document");
    ImportedLevel out{j["unit"].get<std::string>(), j.value("name", ""), Document::fromJson(j["document"].dump()), {}};
    if (out.document.unit() != out.unit) throw ProjectError("level file: its document is for " + out.document.unit() + ", not " + out.unit);

    // Editor uids are unique across a project's units: renumber the ones another unit of this project uses.
    std::set<int32_t> taken;
    for (const auto& [unit, doc] : p.documents())
        if (unit != out.unit)
            for (const auto& [k, v] : doc.section("added").items()) taken.insert(std::stoi(k));
    int32_t next = p.allocateUid();
    for (const auto& [k, v] : out.document.section("added").items()) next = std::max(next, std::stoi(k) + 1);
    Document& d = out.document;
    const json added = d.section("added");
    for (const auto& [k, rec] : added.items()) {
        const int32_t uid = std::stoi(k);
        if (!taken.contains(uid)) continue;
        const int32_t to = next++;
        const std::string from = k, now = std::to_string(to);
        json r = rec;
        r["uid"] = to;
        d.set("added", from, json()), d.set("added", now, r);
        for (const char* s : {"triggers", "water"})
            if (json v = d.get(s, from); !v.is_null()) d.set(s, from, json()), d.set(s, now, v);
        if (json m = d.get("editor", "intro:" + from); !m.is_null()) d.set("editor", "intro:" + from, json()), d.set("editor", "intro:" + now, m);
        out.warnings.push_back("editor object " + from + " renumbered " + now + " (the uid is used by another unit of this project)");
    }
    const json meshes = d.section("meshes");
    for (const auto& [k, rec] : meshes.items())
        if (!std::filesystem::exists(p.dir() / rec.value("asset", ""))) {
            d.set("meshes", k, json());
            out.warnings.push_back("project mesh " + k + " dropped: " + rec.value("asset", "") + " is not in this project");
        }
    return out;
}

Result importLevel(Commands& c, const Project& p, const std::string& text) {
    ImportedLevel in;
    try {
        in = readLevelFile(p, text);
    } catch (const std::exception& e) {
        return {false, e.what(), {}, {}};
    }
    Result r = c.replaceDocument(in.unit, in.document, "Load level " + (in.name.empty() ? in.unit : in.name));
    if (r.ok) r.warnings.insert(r.warnings.end(), in.warnings.begin(), in.warnings.end());
    return r;
}

std::filesystem::path variantPath(const Project& p, const std::string& name) { return p.dir() / "variants" / (name + ".ou-level.json"); }

std::vector<std::string> variants(const Project& p, const std::string& unit) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(p.dir() / "variants", ec)) {
        const std::string f = e.path().filename().string();
        if (!f.ends_with(".ou-level.json")) continue;
        const std::string name = f.substr(0, f.size() - 14);
        if (unit.empty() || variantUnit(p, name) == unit) out.push_back(name);
    }
    std::ranges::sort(out);
    return out;
}

std::string variantUnit(const Project& p, const std::string& name) {
    const json j = json::parse(slurp(variantPath(p, name)), nullptr, false);
    return j.is_object() ? j.value("unit", "") : "";
}

} // namespace ou::edit
