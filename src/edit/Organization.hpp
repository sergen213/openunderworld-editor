// World organisation kept in the project (docs/level-tools.md "World organisation"): layers with editor visibility and
// lock, named selection sets and saved outliner filters live in project.json "settings" (editor-only, never published to
// the game); an instance's layer and tags are its editor metadata ("layer", "tags": Commands::setMeta).
#pragma once

#include "edit/InstanceIndex.hpp"
#include "edit/Key.hpp"
#include "edit/Project.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace ou::edit {

// settings "layers": {name: {"hidden": bool, "locked": bool}}. An instance's metadata "layer" names one; a layer used by
// instances but never set here is shown and editable (no entry = neither hidden nor locked).
struct Layer {
    std::string name;
    bool hidden = false, locked = false;
};
std::vector<Layer> layers(const json& settings, const Project* project = nullptr); // settings' layers plus the ones instances name
void setLayer(json& settings, const Layer& l);
void removeLayer(json& settings, const std::string& name); // instances keep naming it (then shown, unlocked)
bool layerHidden(const json& settings, const json& meta);  // the instance's layer is hidden
bool layerLocked(const json& settings, const json& meta);

std::vector<std::string> tags(const Project& project); // every tag any instance carries, sorted

// settings "selectionSets": {name: ["<unit>|<Key::local>", ...]}
void saveSelectionSet(json& settings, const std::string& name, const std::vector<Key>& keys);
std::vector<Key> selectionSet(const json& settings, const std::string& name); // empty: none
void removeSelectionSet(json& settings, const std::string& name);
std::vector<std::string> selectionSetNames(const json& settings);

// The outliner's filter; settings "outlinerFilters": {name: Filter JSON} saves one under a name.
struct Filter {
    std::string text;                 // case-insensitive substring of label, type, category, id
    uint32_t categories = UINT32_MAX; // bit per edit::Category
    std::string layer, tag, unit;     // empty: any
    bool modifiedOnly = false;        // only instances with an override record in the project (moved, set, added, deleted)
    std::string scriptType;           // "": any; "none": no intro script; "any": a script; else its native base type
    bool operator==(const Filter&) const = default;
};
json filterJson(const Filter& f);
Filter filterFrom(const json& j); // missing fields keep their defaults
void saveFilter(json& settings, const std::string& name, const Filter& f);
std::optional<Filter> savedFilter(const json& settings, const std::string& name);
void removeFilter(json& settings, const std::string& name);
std::vector<std::string> filterNames(const json& settings);

// A record of the key in an engine section of its document (intros / added / imfs / lights / triggers / water).
bool modified(const Project& project, const Key& key);
// Does the instance pass `f`? `meta` = its editor metadata, `scriptBase` = its intro script's native base type ("" none).
bool passes(const Filter& f, const Instance& in, const json& meta, const Project* project, const std::string& scriptBase);

} // namespace ou::edit
