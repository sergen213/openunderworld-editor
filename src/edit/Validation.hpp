// Level and project validation (the editor's Validation panel, docs/validation.md): problems that break a save or a
// level, each with the instance to select when there is one. Pure over its inputs (no World, no UI).
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "edit/Commands.hpp"
#include "edit/InstanceIndex.hpp"
#include "edit/Key.hpp"
#include "edit/Project.hpp"

namespace ou::edit {

struct Issue {
    enum class Level : uint8_t { Error, Warning };
    Level level = Level::Error;
    std::string check; // "project", "deleted-referenced", "duplicate-uid", "non-finite", "outside-unit"
    std::string text;
    std::optional<Key> key; // the instance to select (the referrer for a deleted intro), if it exists
};

struct ValidationInput {
    const std::vector<Instance>* instances = nullptr; // the loaded units' instances (InstanceIndex::all)
    // Every intro uid each loaded unit places, duplicates kept (InstanceIndex keeps one per uid): overlap check.
    std::map<std::string, std::vector<int32_t>> unitUids;
    // World AABB {min, max} of each loaded unit's collision (missing: no bounds check for its intros).
    std::map<std::string, std::array<glm::vec3, 2>> unitBounds;
    float margin = 2000; // intros this far outside their unit's bounds still pass (props over the edge, sky objects)
    const Project* project = nullptr;
    OriginalUnits original; // the game data's unit (null: Document::validate is skipped)
    // Runtime references between intros: referrer uid -> uids it names (script::Object::added, camera triggers ...).
    std::map<int32_t, std::vector<int32_t>> references;
};

std::vector<Issue> validate(const ValidationInput& in);

} // namespace ou::edit
