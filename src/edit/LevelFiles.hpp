// Level override files (docs/level-tools.md "Level files"): a unit's override document saved under a name, outside the
// game data. The game's DRMs are never written; a "level" here is always the base unit plus this document.
//   {"schema": "ou-level", "version": 1, "unit": base unit, "name": label,
//    "document": the project document (levels/<unit>.json form: engine overrides + "editor"),
//    "resolved": [the unit's intros with the overrides applied: {uid, objectId, position, rotation, scale, flags [4],
//                 scriptId, data (bool), editor (bool)}]}  (for other tools; ignored on import)
// Variants (Save As / Duplicate) are such files in <project>/variants/<name>.ou-level.json; Export writes one anywhere;
// Import / Load replaces the unit's document in the open project with the file's (one undo step).
#pragma once

#include "edit/Commands.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace ou::edit {

// The file for `unit` as the project has it now.
json levelFile(const Commands& c, const Project& p, const std::string& unit, const std::string& name);
// Reads a file's text into the unit's new document: editor uids that collide with the project's other units are
// renumbered (records and "intro:<uid>" metadata follow); project meshes whose asset the project lacks are dropped
// (warned). Throws ProjectError for a malformed file.
struct ImportedLevel {
    std::string unit, name;
    Document document;
    std::vector<std::string> warnings;
};
ImportedLevel readLevelFile(const Project& p, const std::string& text);
// readLevelFile + Commands::replaceDocument; `unit` (empty: the file's) must be the file's base unit.
Result importLevel(Commands& c, const Project& p, const std::string& text);

std::filesystem::path variantPath(const Project& p, const std::string& name); // <project>/variants/<name>.ou-level.json
std::vector<std::string> variants(const Project& p, const std::string& unit = {}); // names, of one base unit (empty: all)
std::string variantUnit(const Project& p, const std::string& name);                // its base unit ("" unreadable)

} // namespace ou::edit
