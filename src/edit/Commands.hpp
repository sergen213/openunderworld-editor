// The editor's command service (docs/ARCHITECTURE.md §4 "Applying an edit live", §5 "Command registry"): every UI
// action that changes a level calls one of these. Each produces one History transaction of document changes and is
// applied live to an attached World: intro moves through World::setIntroPlacement (the host moves the meshes in
// Hooks::moved), everything else by publishing the project's overrides (formats::setUnitOverrides) and re-entering the
// unit (World::reenterUnit). Undo / redo take the same path.
#pragma once

#include "edit/History.hpp"
#include "edit/Key.hpp"
#include "edit/Project.hpp"
#include "game/Game.hpp"

#include <glm/glm.hpp>

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ou::edit {

struct Transform {
    glm::vec3 position{0}, rotation{0}, scale{1}; // unit frame; Euler radians, R = Rx * Ry * Rz
};
glm::mat4 toMatrix(const Transform& t);   // T * Rx * Ry * Rz * S
Transform fromMatrix(const glm::mat4& m); // its inverse for such matrices

struct Result {
    bool ok = true;
    std::string error;                 // why nothing changed (ok == false)
    std::vector<std::string> warnings; // done, but worth telling (script references to a deleted intro, ...)
    std::vector<Key> created;          // duplicate / create: the new instances
};

// The unit as the game data has it (formats::parseOriginalUnit), nullopt for an unknown unit.
using OriginalUnits = std::function<std::optional<formats::Unit>(const std::string& unit)>;
OriginalUnits originalUnits(const cdc::BigfileSet& bigfile); // cached per unit

class Commands {
public:
    Commands(Project& project, History& history, OriginalUnits originals);

    // The live target; null world = data only. `bigfile` publishes the overrides (formats::setUnitOverrides).
    void attach(game::World* world, const cdc::BigfileSet* bigfile);
    struct Hooks {
        std::function<void(const std::string& unit, int32_t uid, const glm::mat4& world)> moved; // meshes "@intro <uid>"
        std::function<void()> beforeReenter; // drop the host's cached unit scenes (World::reenterUnit follows)
        std::function<void()> afterReenter;  // rebuild the render scene, the instance index
        std::function<void(const std::string& unit)> unitDataChanged; // an IMF / light edit: re-decode that unit's scene
        // Editor-only changes laid over the project's overrides when they are published (never saved).
        std::function<void(std::map<std::string, formats::UnitOverrides>& set)> preview;
    } hooks;

    // Moves instances (intros, IMFs; lights take only the position). `mergeKey` != 0 folds successive calls (a gizmo
    // drag) into one undo step; call endDrag() when the drag ends.
    Result setTransform(std::span<const Key> keys, std::span<const Transform> transforms, uint64_t mergeKey = 0);
    void endDrag();
    // Sets one field of an instance's override record by JSON pointer below it: intros "objectId", "flags",
    // "scale"; added intros the same plus "marker"; IMFs "matrix"; lights "values/radius", "values/color", "values/lit".
    // Refused (nothing changes) when the result is not a valid document for the unit.
    Result setProperty(const Key& key, std::string_view field, json value);
    // The unit's environment (fog, ambient, sun, shadows: formats::EnvironmentValues) field by JSON pointer below its
    // values ("fogFar", "sunColor", "pssmSplits/0"); the first edit records the unit's own values as the original.
    // An empty field with a null value: the unit's own environment again.
    Result setEnvironment(const std::string& unit, std::string_view field, json value);
    // A `watervolume` intro's water field (formats::WaterValues JSON pointer below "values": "depth", "halfExtents/2",
    // "wave/1/0"); `original` = the intro data's own values (formats::WaterValues::read, as JSON), recorded on the first
    // edit. The unit re-enters (game::findWater reads it at load). An empty field with a null value: the original again.
    Result setWater(const std::string& unit, int32_t uid, const json& original, std::string_view field, json value);
    // A terrain group's collision on (true) or off (false) as the unit loads, by its unit model-list index
    // (collision::CollisionMesh::setTerrainGroupEnabled's key); null: the data's own state again. The unit re-enters.
    Result setTerrainGroup(const std::string& unit, uint32_t model, json enabled);
    // A trigger volume / plane's shape (formats::TriggerOverride: "type", "half/0", "radius", "oneSided" below its
    // "values"); `original` = the intro data's shape (formats::TriggerShape) as JSON, null for an intro without data
    // (an editor-added volume). The unit re-enters (script::Runtime reads it at introduce). An empty field with a value:
    // the whole shape; with null: the data's own shape again (refused for intros without data: they need one).
    Result setTrigger(const std::string& unit, int32_t uid, const json& original, std::string_view field, json value);
    // New editor intros copying `keys` (intros only), moved by `offset`.
    Result duplicate(std::span<const Key> keys, glm::vec3 offset = glm::vec3(0));
    Result create(const std::string& unit, uint16_t objectId, const Transform& t);
    // A palette placement (one transaction): a new editor intro of `objectId`, copying the unit's intro `copyOf`
    // (its data, script, spline) when given, with `flags`; `trigger` (a TriggerShape JSON) gives it a trigger override.
    Result place(const std::string& unit, uint16_t objectId, const Transform& t, std::optional<int32_t> copyOf,
                 std::array<uint8_t, 4> flags, json trigger = nullptr);
    // Retail intros get a tombstone ("deleted"); editor intros are removed. Warns about script objects whose functions
    // name the intro (script::Object::links, from script::functionTargets) when a World is attached.
    Result remove(std::span<const Key> keys);
    // Project meshes (Document "meshes", formats::ProjectMeshPlacement): a new placement of `asset` (project-relative
    // .oumesh); setMesh replaces a placement's record (null removes it). Both re-enter the unit when it is loaded.
    Result placeMesh(const std::string& unit, const std::string& asset, const Transform& t, bool collide);
    Result setMesh(const std::string& unit, int32_t uid, json record);
    // Editor metadata (the document's "editor" section; the game never reads it): "label", "tags" (array), "layer",
    // "group", "locked" (bool: transform / property / remove refuse), "hidden" (bool: editor visibility). null clears.
    Result setMeta(std::span<const Key> keys, std::string_view field, json value);
    Result rename(const Key& key, std::string label) { return setMeta(std::span(&key, 1), "label", std::move(label)); }
    json meta(const Key& key) const; // {} when none
    bool locked(const Key& key) const; // its own "locked", or its layer's (project settings "layers", edit/Organization)

    // The unit's whole document replaced by `doc` (its sections; one undo step, the unit re-enters): a level variant or
    // an imported override set. Refused (nothing changes) when `doc` is not valid for the unit.
    Result replaceDocument(const std::string& unit, const Document& doc, std::string label);
    // Several commands as one transaction (one undo step, applied live once at the end): commands between beginBatch
    // and endBatch record their changes into it instead of pushing their own. A refused command changes nothing (the
    // batch keeps the others); endBatch(label, false) drops the whole batch. Batches do not nest.
    void beginBatch();
    Result endBatch(std::string label, bool keep = true);
    bool batching() const { return batch_.has_value(); }

    // Replaces `unit`'s event graph (the engine's JSON form, game/EventGraph.hpp; null removes it) as one transaction
    // (`mergeKey` != 0 folds a node drag into one). Refused when the graph is not valid (game::graph::fromJson). The
    // world is not touched: the editor's GraphRuntime reads the project's graphs.
    static constexpr const char* kGraphSection = "graph"; // the Change section of graph edits
    Result setGraph(const std::string& unit, json graph, std::string label, uint64_t mergeKey = 0);
    // Replaces `object`'s animation edit document (anim/AnimOverrides.hpp JSON; null or an empty one removes it) as one
    // transaction (`mergeKey` != 0 folds a key drag). Refused when the document is malformed, names another object or holds
    // a clip the engine cannot encode. Published at once (anim::setAnimOverrides) and the attached world re-reads its clips
    // (World::reloadAnims): Lara, enemies and script objects play the edit live; undo / redo take the same path.
    static constexpr const char* kAnimSection = "anim";
    Result setAnimEdits(const std::string& object, json doc, std::string label, uint64_t mergeKey = 0);
    // Sound emitter overrides (formats::SfxMarkerOverride, the document's "sfxMarkers"): marker `index` of `unit`'s
    // audio::parseSfxMarkers list gets `record` ({"id", "original", "position"?, "radius"?}; null: the original back),
    // published at once (GameSound re-reads the markers). One undo step; `mergeKey` folds a drag.
    static constexpr const char* kSfxSection = "sfxMarkers";
    Result setSfxMarker(const std::string& unit, size_t index, json record, std::string label, uint64_t mergeKey = 0);

    bool undo() { return history_.undo(); }
    bool redo() { return history_.redo(); }
    // Publishes the overrides now (a drag publishes only at its end: setUnitOverrides re-reads the units' DRMs), and
    // reloads the unit once when the drag moved an intro whose runtime state needs it (World::PlacementEdit::needsReenter).
    void flush();

    // The current values: the unit with the project's overrides; an instance's transform there.
    std::optional<formats::Unit> effectiveUnit(const std::string& unit) const;
    std::optional<Transform> transform(const Key& key) const;

private:
    struct Builder;
    Result commit(Builder& b, std::string label, uint64_t mergeKey);
    void write(const Transaction& t, bool undo);
    void live(const Transaction& t, bool undo);
    void publish();
    void publishAnims(bool reload);
    void reloadWorldAnims();
    static std::pair<std::string, std::string> address(const Key& k); // document (section, key)

    Project& project_;
    History& history_;
    OriginalUnits originals_;
    game::World* world_ = nullptr;
    const cdc::BigfileSet* bigfile_ = nullptr;
    std::optional<Transaction> batch_;
    bool unpublished_ = false;
    bool animsPending_ = false;    // animation edits published by a key drag: the world re-reads at flush()
    bool deferredReenter_ = false; // a merged drag moved an intro that needs a reload: flush() does it
};

} // namespace ou::edit
