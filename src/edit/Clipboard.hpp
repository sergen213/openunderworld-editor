// Copy / paste of placed objects as JSON text (docs/level-tools.md "Copy and paste"), through the system clipboard: the
// same or another unit, the same or another project.
//   {"schema": "ou-editor-clipboard", "version": 1, "centre": [x, y, z], "items": [
//     {"unit", "uid", "objectId", "position", "rotation", "scale", "flags": [4], "copyOf": uid | null,
//      "needsSource": bool, "trigger": TriggerShape JSON | null}]}
// Intro data and scripts live in their unit's DRM: an item that needs them ("needsSource": the intro has data, a script
// or a spline) pastes only into its own unit, as a copy of the retail intro "copyOf". Others paste anywhere as new blank
// intros of the type (with the trigger shape, when copied).
#pragma once

#include "edit/Commands.hpp"

#include <span>
#include <string>
#include <variant>

namespace ou::edit {

// The intros among `keys` (others: an error); the copy text's JSON.
std::variant<json, std::string> copyItems(const Commands& c, const Project& p, std::span<const Key> keys);
// New editor intros in `unit`, the items' centre at `at` (unit frame), one undo step. Refused items are warnings; an
// invalid text or nothing pasted is an error (nothing changes).
Result pasteItems(Commands& c, const std::string& text, const std::string& unit, glm::vec3 at);

} // namespace ou::edit
