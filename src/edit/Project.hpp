// Editor project (docs/ARCHITECTURE.md §4 "Non-destructive data layers", "Saving"): a directory the user chose, never
// inside the game directory:
//   project.json      {"schema": "ou-editor-project", "version": 2, "name", "description", "author", "notes", "gameDir",
//                      "settings": {"startLevel"?, …}}
//   levels/<unit>.json one Document per edited unit: the engine's unit override document (formats/Overrides.hpp,
//                      read as is by formats::loadOverrides) plus the editor's own "editor" metadata section
//   assets/, generated/, .autosave/, .cache/
// Writes are atomic (temp file, fsync, rename; the previous file kept as .bak) and validated first.
#pragma once

#include "anim/AnimOverrides.hpp"
#include "edit/Key.hpp"
#include "formats/Formats.hpp"
#include "formats/Overrides.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace ou::edit {

using nlohmann::json;

struct ProjectError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Versioned migration: step n turns a version-n document into version n + 1 (in place).
using Migrations = std::map<int, std::function<void(json&)>>;
// Migrates `doc[field]` from its version up to `target` with `steps`. Throws ProjectError for a newer version than
// `target` or a missing step.
void migrate(json& doc, const char* field, int target, const Migrations& steps);
// The editor's own chains (Project.cpp: the format history), the defaults of Project::open and Document::fromJson.
const Migrations& projectMigrations();  // project.json "version"
const Migrations& documentMigrations(); // levels/<unit>.json "editorVersion"
const Migrations& animationMigrations(); // animations/<object>.json "version" (anim::kAnimOverridesVersion)

// A Document section (docs/ARCHITECTURE.md §5 "Adding a project section"). In memory every section is an object keyed
// by string; a UidArray section is written as a uid-ordered array of records carrying "uid". Engine sections form the
// engine part (formats::overridesFromJson reads them); the others are the editor's own, beside it in the file.
struct DocumentSection {
    const char* name;
    enum class Kind : uint8_t { Keyed, UidArray } kind = Kind::Keyed;
    bool engine = true;
};

// One unit's overrides as the editor edits them. Sections hold one JSON record per key, in the engine schema:
//   "intros"  uid -> {position, rotation, scale, objectId, flags, deleted}   (retail intros)
//   "added"   uid -> {uid, copyOf, objectId, position, rotation, scale, flags, marker} (editor intros)
//   "imfs"    index -> {original, matrix}
//   "lights"  index -> {original, values}
//   "meshes"  uid -> {uid, asset, position, rotation, scale, collide} (project meshes; asset project-relative)
//   "environment" "original" / "values" -> the unit's fog, ambient, sun, shadows (formats::EnvironmentValues JSON)
//   "water"   watervolume uid -> {original, values} (formats::WaterValues JSON; game::findWater applies them)
//   "terrainGroups" unit model-list index -> true | false (a terrain group's collision at load; game::loadUnitData)
//   "editor"  Key::local() -> {label, tags, layer, group, locked, hidden} (editor metadata, ignored by the engine)
class Document {
public:
    static constexpr int kVersion = 1; // "editorVersion" (the engine part has its own "version")
    using Section = DocumentSection;
    static constexpr Section kSections[] = {
        {"intros"}, {"added", Section::Kind::UidArray}, {"imfs"}, {"lights"}, {"environment"}, {"water"},
        {"meshes", Section::Kind::UidArray}, {"sfxMarkers"}, {"terrainGroups"}, {"triggers"},
        {"editor", Section::Kind::Keyed, false}};

    explicit Document(std::string unit = {});
    const std::string& unit() const { return unit_; }

    // The record at (section, key); null when absent.
    json get(std::string_view section, std::string_view key) const;
    // Sets it; null removes it.
    void set(std::string_view section, std::string_view key, json value);
    const json& section(std::string_view s) const;
    bool empty() const; // nothing in any section
    size_t records() const; // records over every section (the Project Settings contents' override count)

    // The engine form: formats::overridesFromJson of the engine part. Throws cdc::FormatError when a record is malformed.
    formats::UnitOverrides overrides() const;
    std::string toJson() const; // the file (engine document + "editor" + "editorVersion")
    static Document fromJson(std::string_view text, const Migrations& steps = documentMigrations());
    // Problems that stop a save: malformed records, unknown uids / indices, mismatched originals, editor uids that are
    // not in the editor range or collide (formats::applyOverrides on `original`).
    std::vector<std::string> validate(const formats::Unit& original) const;

private:
    json enginePart() const;
    std::string unit_;
    json data_;
};

// Writes `text` to `path` atomically: `path`.tmp written, fsynced and read back (a mismatch throws, nothing replaced),
// the old file copied to `path`.bak, the temp file renamed over `path`, the directory fsynced. A crash leaves the old
// file or the new one, plus at most a stray .tmp.
void writeAtomic(const std::filesystem::path& path, std::string_view text);

// Why `dir` cannot hold a new project ("" = it can): Project::create's refusals plus an absolute path, a known game
// directory and not a file. The editor's New Project dialog and the launcher's wizard show it.
std::string newProjectProblem(const std::filesystem::path& dir, const std::filesystem::path& gameDir);
std::string openProjectProblem(const std::filesystem::path& dir); // "" = it holds a project.json

class Project {
public:
    static constexpr int kVersion = 2; // 2: "description", "author", "notes"
    // Creates the layout in `dir` (made if missing; refused when it holds a project already or lies inside `gameDir`).
    // `templateDir` (optional): an existing project whose levels/, assets/, generated/, variants/ and settings the new
    // one starts with (opened first, so a malformed template is refused before anything is made).
    static Project create(const std::filesystem::path& dir, std::string name, const std::filesystem::path& gameDir,
                          const std::filesystem::path& templateDir = {});
    static Project open(const std::filesystem::path& dir, const Migrations& projectSteps = projectMigrations(),
                        const Migrations& documentSteps = documentMigrations(),
                        const Migrations& animationSteps = animationMigrations());
    // project.json alone (migrated; no level documents read): what a project browser lists. Throws ProjectError.
    struct Info {
        std::string name, description, author;
        std::filesystem::path gameDir;
        json settings; // "startLevel": the unit ou-editor --project opens without --level (absent: chapter 0's)
        int version = 0; // project.json's own, before migration
    };
    static Info info(const std::filesystem::path& dir, const Migrations& projectSteps = projectMigrations());

    const std::filesystem::path& dir() const { return dir_; }
    const std::string& name() const { return name_; }
    const std::filesystem::path& gameDir() const { return gameDir_; }
    json& settings() { return settings_; }
    const json& settings() const { return settings_; }
    // Free text kept in project.json (Project Settings); saved with the project.
    struct Details {
        std::string description, author, notes;
        bool operator==(const Details&) const = default;
    };
    Details& details() { return details_; }
    const Details& details() const { return details_; }
    void setName(std::string name) { name_ = std::move(name); }
    void setGameDir(std::filesystem::path dir) { gameDir_ = std::move(dir); } // the install the project was made for
    int openedVersion() const { return openedVersion_; } // project.json's version when opened (0 for a new project)

    Document& document(const std::string& unit); // made empty when absent
    const Document* find(const std::string& unit) const;
    const std::map<std::string, Document>& documents() const { return documents_; }

    // Event graphs (docs/event-graph.md): one authored graph per unit, levels/<unit>.graph.json in the engine's schema
    // (game/EventGraph.hpp, validated with game::graph::fromJson). graph() is null when the unit has none; setGraph(null)
    // removes it (its file goes at the next save). graphsVersion() bumps on every change (open, set, recover).
    const std::map<std::string, json>& graphs() const { return graphs_; }
    json graph(const std::string& unit) const;
    void setGraph(const std::string& unit, json graph);
    uint64_t graphsVersion() const { return graphsVersion_; }

    // Animation edits (docs/animation.md "Editing"): one document per object (the DRM stem, lower case), animations/<object>.json
    // in the engine's anim/AnimOverrides.hpp schema (versioned; animationMigrations()). anim() is null when the object has
    // none; setAnim(null) removes it. animsVersion() bumps on every change (open, set, recover). animSet() is what to
    // publish (anim::setAnimOverrides); throws cdc::FormatError on a malformed document.
    const std::map<std::string, json>& animations() const { return anims_; }
    json anim(const std::string& object) const;
    void setAnim(const std::string& object, json doc);
    uint64_t animsVersion() const { return animsVersion_; }
    anim::AnimOverrideSet animSet() const;

    // Validates every document against its unit's original data (`original`, e.g. formats::parseOriginalUnit of the
    // bigfile's DRM; null skips that check, malformed records are still refused) and every graph, and writes
    // project.json, every document and graph atomically. Throws ProjectError listing every problem; nothing is written
    // then. Removes the autosaves.
    void save(const std::function<std::optional<formats::Unit>(const std::string& unit)>& original = {});
    // Writes every non-empty document and every graph to .autosave/ (no validation: a recovery copy).
    void autosave() const;
    // Units whose document or graph autosave is newer than the saved file (or that have no saved file): crash recovery.
    std::vector<std::string> recoverable() const;
    void recover(const std::string& unit); // replaces the document and / or graph with its newer autosave
    void discardAutosaves(); // removes every autosave (the user chose to drop the unsaved edits)
    // Save As: the saved files (levels/, assets/, generated/, variants/, screenshots/) copied to `dir`, which becomes the
    // project's directory, then save() there. Refused (ProjectError, nothing written) as newProjectProblem(dir,
    // gameDir) refuses, or inside this project.
    void saveAs(const std::filesystem::path& dir, const std::filesystem::path& gameDir,
                const std::function<std::optional<formats::Unit>(const std::string& unit)>& original = {});

    // The set to publish (formats::setUnitOverrides); throws cdc::FormatError on a malformed document.
    std::map<std::string, formats::UnitOverrides> overrides() const;
    // Next free editor uid (formats::editorUid) over every document of the project.
    int32_t allocateUid() const;
    int32_t allocateMeshUid(const std::string& unit) const; // next free project mesh uid of the unit

private:
    std::filesystem::path dir_, gameDir_;
    std::string name_;
    Details details_;
    int openedVersion_ = 0;
    json settings_ = json::object();
    std::map<std::string, Document> documents_;
    std::map<std::string, json> graphs_;
    std::set<std::string> removedGraphs_; // setGraph(null) of a unit whose graph file may exist: deleted by save()
    uint64_t graphsVersion_ = 0;
    std::map<std::string, json> anims_;     // animation edits per object (animations/<object>.json)
    std::set<std::string> removedAnims_;    // setAnim(null) of an object whose file may exist: deleted by save()
    uint64_t animsVersion_ = 0;
};

} // namespace ou::edit
