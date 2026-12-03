// The placement palette's data (docs/level-tools.md "Placement palette"): every object type the game's units place,
// classified as the engine classifies their intros (game::loadUnitData's pickups / checkpoints / breakables / grapples /
// vehicles, script::Runtime's object kinds, ai::isEnemyObject), with where each is used and how the editor can place
// one in a given unit (a copy of an intro of that unit, a blank intro, or not at all and why).
#pragma once

#include "cdc/Cdc.hpp"
#include "edit/InstanceIndex.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace ou::edit {

// The level units in unitlist.txt order (base names, "l1_baldrs_hall").
std::vector<std::string> unitList(const cdc::BigfileSet& bigfile);

struct PlaceType {
    uint16_t objectId = 0;
    std::string name;                       // objectlist.txt ("marker" for 0xFFFA)
    Category category = Category::Prop;     // its intros' InstanceIndex category (the most common one)
    std::string runtime;                    // script::Runtime's kind of its intros ("volume", "plane", "switch", "door", "scripted"), "" none
    std::map<std::string, uint32_t> units;  // unit -> retail intros of this type there
    uint32_t total = 0;
    std::array<uint8_t, 4> flags{};         // the most common Intro::flags (+0x70..+0x73)
    uint32_t withData = 0, withScript = 0;  // intros carrying intro data / an intro script
    uint32_t links = 0;                     // most distinct intros one intro script of this type names (script::functionTargets)
    std::map<std::string, int32_t> example; // unit -> the first retail intro of this type there (the copy source)
};

// How a type can be placed in `unit`.
// One unit of the install as the level list shows it (from the same scan).
struct UnitInfo {
    std::string name;
    uint64_t bytes = 0;      // the unit DRM's bigfile record size
    int chapter = -1;        // game::chapterOfUnit (-1 none: shared / not in a chapter)
    bool chapterStart = false; // a chapter starts here (game::chapterIndex)
    uint32_t intros = 0, imfs = 0, lights = 0, portals = 0, objectTypes = 0; // retail counts (objectTypes: distinct ids)
    std::vector<std::string> neighbours; // portal destinations, sorted, unique
    bool operator==(const UnitInfo&) const = default;
};

struct PlaceHow {
    enum class Mode : uint8_t { None, Copy, Blank } mode = Mode::None;
    int32_t copyOf = 0; // Copy: the unit's intro whose data, script and spline the new one copies
    std::string note;   // Copy / Blank: what the new instance carries and lacks; None: why it cannot be placed there
};
PlaceHow placeHow(const PlaceType& t, const std::string& unit);
// A blank trigger volume / plane gets this shape (formats::UnitOverrides::triggers): a 200-unit box / a 200x200 plane.
bool needsTriggerShape(const PlaceType& t);

// Scans every unit of unitlist.txt on background threads (a unit's game::loadUnitData and script types; units the
// install lacks are skipped). Editor-added intros (formats::isEditorUid) are not counted; the scan reads units as parseUnit does, so a
// project's published edits of retail intros (type changes, deletions) show in it.
class PlacementCatalog {
public:
    PlacementCatalog() = default;
    PlacementCatalog(const PlacementCatalog&) = delete;
    PlacementCatalog& operator=(const PlacementCatalog&) = delete;
    ~PlacementCatalog() { stop(); }

    // No-op when started; `bigfile` must outlive the scan. `cacheFile` (empty: none): a finished scan of the same install
    // (archive paths, sizes, times) is read from it instead of scanning, and a finished scan written to it.
    void start(const cdc::BigfileSet& bigfile, std::filesystem::path cacheFile = {});
    bool cached() const { return cached_; } // read from the cache file
    void stop();
    bool started() const { return bigfile_ != nullptr; }
    bool ready() const { return done_ == total_ && total_ > 0; }
    size_t unitsDone() const { return done_; }
    size_t unitsTotal() const { return total_; }
    // Merges finished units into types(); true when they changed.
    bool poll();
    void wait(); // until the scan has finished (tests), merging

    const std::vector<PlaceType>& types() const { return types_; } // by name
    const PlaceType* find(uint16_t objectId) const;
    const std::vector<std::string>& errors() const { return errors_; } // units that failed to load
    const std::vector<UnitInfo>& unitInfos() const { return infos_; }  // the scanned units (installed ones), by name
    const UnitInfo* unitInfo(const std::string& name) const;
    uint64_t revision() const { return revision_; }

private:
    struct UnitScan {
        std::string unit, error;
        std::vector<std::pair<uint16_t, PlaceType>> rows; // per type: this unit's part (units / example of one unit)
        std::map<uint16_t, std::map<std::array<uint8_t, 4>, uint32_t>> flags;
        std::map<uint16_t, std::map<Category, uint32_t>> categories;
        std::optional<UnitInfo> info;
    };
    void work(std::stop_token st);

    const cdc::BigfileSet* bigfile_ = nullptr;
    std::filesystem::path cacheFile_;
    std::string key_;
    bool cached_ = false;
    std::vector<std::string> units_;
    std::map<uint16_t, std::string> names_; // objectlist.txt
    std::atomic<size_t> next_{0}, done_{0};
    size_t total_ = 0;
    std::vector<PlaceType> types_;
    std::map<uint16_t, std::map<std::array<uint8_t, 4>, uint32_t>> flags_;
    std::map<uint16_t, std::map<Category, uint32_t>> categories_;
    std::vector<std::string> errors_;
    std::vector<UnitInfo> infos_;
    uint64_t revision_ = 0;
    std::mutex m_;
    std::vector<UnitScan> finished_;
    std::map<std::string, bool> enemy_; // ai::isEnemyObject by name (under m_)
    std::vector<std::jthread> workers_;
};

} // namespace ou::edit
