#include "edit/Organization.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace ou::edit {
namespace {

const json& member(const json& settings, const char* key) {
    static const json empty = json::object();
    return settings.is_object() && settings.contains(key) && settings[key].is_object() ? settings[key] : empty;
}

std::vector<std::string> names(const json& settings, const char* key) {
    std::vector<std::string> out;
    for (const auto& [n, v] : member(settings, key).items()) out.push_back(n);
    return out;
}

std::string layerOf(const json& meta) { return meta.is_object() && meta.contains("layer") && meta["layer"].is_string() ? meta["layer"].get<std::string>() : ""; }

bool contains(std::string_view text, std::string_view filter) {
    const auto lower = [](unsigned char c) { return std::tolower(c); };
    return filter.empty() || !std::ranges::search(text, filter, {}, lower, lower).empty();
}

} // namespace

std::vector<Layer> layers(const json& settings, const Project* project) {
    std::vector<Layer> out;
    for (const auto& [n, v] : member(settings, "layers").items()) out.push_back({n, v.value("hidden", false), v.value("locked", false)});
    if (project)
        for (const auto& [unit, doc] : project->documents())
            for (const auto& [k, m] : doc.section("editor").items())
                if (const std::string l = layerOf(m); !l.empty() && std::ranges::find(out, l, &Layer::name) == out.end()) out.push_back({l});
    std::ranges::sort(out, {}, &Layer::name);
    return out;
}

void setLayer(json& settings, const Layer& l) { settings["layers"][l.name] = {{"hidden", l.hidden}, {"locked", l.locked}}; }

void removeLayer(json& settings, const std::string& name) {
    if (settings.contains("layers")) settings["layers"].erase(name);
}

bool layerHidden(const json& settings, const json& meta) {
    const std::string l = layerOf(meta);
    return !l.empty() && member(settings, "layers").value(l, json::object()).value("hidden", false);
}

bool layerLocked(const json& settings, const json& meta) {
    const std::string l = layerOf(meta);
    return !l.empty() && member(settings, "layers").value(l, json::object()).value("locked", false);
}

std::vector<std::string> tags(const Project& project) {
    std::set<std::string> out;
    for (const auto& [unit, doc] : project.documents())
        for (const auto& [k, m] : doc.section("editor").items())
            if (m.is_object() && m.contains("tags") && m["tags"].is_array())
                for (const auto& t : m["tags"])
                    if (t.is_string()) out.insert(t.get<std::string>());
    return {out.begin(), out.end()};
}

void saveSelectionSet(json& settings, const std::string& name, const std::vector<Key>& keys) {
    json a = json::array();
    for (const Key& k : keys) a.push_back(k.unit + "|" + k.local());
    settings["selectionSets"][name] = std::move(a);
}

std::vector<Key> selectionSet(const json& settings, const std::string& name) {
    std::vector<Key> out;
    const json& sets = member(settings, "selectionSets");
    if (!sets.contains(name) || !sets[name].is_array()) return out;
    for (const auto& v : sets[name]) {
        if (!v.is_string()) continue;
        const std::string s = v.get<std::string>();
        const size_t bar = s.find('|');
        if (bar == std::string::npos) continue;
        if (auto k = Key::parseLocal(s.substr(0, bar), std::string_view(s).substr(bar + 1))) out.push_back(std::move(*k));
    }
    return out;
}

void removeSelectionSet(json& settings, const std::string& name) {
    if (settings.contains("selectionSets")) settings["selectionSets"].erase(name);
}

std::vector<std::string> selectionSetNames(const json& settings) { return names(settings, "selectionSets"); }

json filterJson(const Filter& f) {
    return {{"text", f.text}, {"categories", f.categories}, {"layer", f.layer}, {"tag", f.tag},
            {"unit", f.unit}, {"modifiedOnly", f.modifiedOnly}, {"scriptType", f.scriptType}};
}

Filter filterFrom(const json& j) {
    Filter f;
    if (!j.is_object()) return f;
    f.text = j.value("text", f.text), f.categories = j.value("categories", f.categories), f.layer = j.value("layer", f.layer);
    f.tag = j.value("tag", f.tag), f.unit = j.value("unit", f.unit), f.modifiedOnly = j.value("modifiedOnly", f.modifiedOnly);
    f.scriptType = j.value("scriptType", f.scriptType);
    return f;
}

void saveFilter(json& settings, const std::string& name, const Filter& f) { settings["outlinerFilters"][name] = filterJson(f); }

std::optional<Filter> savedFilter(const json& settings, const std::string& name) {
    const json& all = member(settings, "outlinerFilters");
    if (!all.contains(name)) return std::nullopt;
    return filterFrom(all[name]);
}

void removeFilter(json& settings, const std::string& name) {
    if (settings.contains("outlinerFilters")) settings["outlinerFilters"].erase(name);
}

std::vector<std::string> filterNames(const json& settings) { return names(settings, "outlinerFilters"); }

bool modified(const Project& project, const Key& key) {
    const Document* d = project.find(key.unit);
    if (!d) return false;
    const std::string id = std::to_string(key.id);
    switch (key.kind) {
    case Kind::Intro:
        for (const char* s : {"intros", "added", "triggers", "water"})
            if (!d->get(s, id).is_null()) return true;
        return false;
    case Kind::Imf: return !d->get("imfs", id).is_null();
    case Kind::Light: return !d->get("lights", id).is_null();
    case Kind::Portal: return false;
    }
    return false;
}

bool passes(const Filter& f, const Instance& in, const json& meta, const Project* project, const std::string& scriptBase) {
    if (!(f.categories >> int(in.category) & 1)) return false;
    if (!f.unit.empty() && in.key.unit != f.unit) return false;
    if (!f.layer.empty() && layerOf(meta) != f.layer) return false;
    if (!f.tag.empty()) {
        const bool has = meta.is_object() && meta.contains("tags") && meta["tags"].is_array() &&
                         std::ranges::find(meta["tags"], json(f.tag)) != meta["tags"].end();
        if (!has) return false;
    }
    if (f.modifiedOnly && !(project && modified(*project, in.key))) return false;
    if (f.scriptType == "none" ? in.scriptId != 0 : f.scriptType == "any" ? in.scriptId == 0 : !f.scriptType.empty() && scriptBase != f.scriptType)
        return false;
    if (f.text.empty()) return true;
    const std::string label = meta.is_object() && meta.contains("label") && meta["label"].is_string() ? meta["label"].get<std::string>() : "";
    const std::string id = in.key.kind == Kind::Intro ? std::to_string(in.key.id) : in.key.local();
    return contains(label + " " + in.typeName + " " + in.name + " " + categoryName(in.category) + " " + kindName(in.key.kind) + " " + id, f.text);
}

} // namespace ou::edit
