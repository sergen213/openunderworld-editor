// The editor's asset inventory (Content Browser; docs/content.md): every record of the game's bigfile set and the open
// project's own files. Original data is read only.
//
// Names: a bigfile stores only path hashes (docs/formats/CONTAINERS.md §1.3), so a record is named when a path built
// from a name source hashes to it: unitlist.txt (levels, with their folders), objectlist.txt (object DRMs), the
// dependency lists in DRM headers (followed recursively from every named DRM), and a few fixed paths of tru.exe
// (objectlist.txt, unitlist.txt, objlist.dat, locals.bin). Records no source names are listed by hash.
//
// DRM headers (dependencies, the section table) are read by a background thread (cdc::readDrmHeader: the leading CDRM
// blocks only), named DRMs first, then the 4-byte magic of every unnamed record (its kind). poll() merges finished
// work on the caller's thread; everything else is single-threaded.
#pragma once

#include "cdc/Cdc.hpp"

#include <array>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ou::edit {

enum class AssetKind : uint8_t {
    Unit,      // a level unit DRM (unitlist.txt)
    Object,    // an object DRM (objectlist.txt; placeable by its id)
    Drm,       // another named DRM (a dependency that is neither: g_pda, streamed groups, ...)
    Texture,   // DRM section type 5 (unique by section id over the install)
    Material,  // type 10
    Mesh,      // type 12 (render resource)
    Animation, // type 2
    Sound,     // type 6 (wave)
    Record,    // a bigfile record that is not a DRM (or one no source names): kind from its magic
    File,      // a project file (assets/, generated/)
};
inline constexpr size_t kAssetKinds = size_t(AssetKind::File) + 1;
const char* assetKindName(AssetKind k);
// The section kind of a DRM section type (nullopt: not listed as an asset of its own).
std::optional<AssetKind> sectionAssetKind(cdc::SectionType t);

struct Asset {
    std::string id;     // unique: bigfile path ("pc-w\\lara.drm"), "<section type>:<section id>" ("texture:1234"),
                        // "0x1234abcd" (an unnamed record), "project:<relative path>"
    std::string name;   // what the browser shows
    std::string folder; // tree path: "Levels/l1", "Objects", "Other DRMs", "Textures", "Bigfile/Unnamed", "Project/assets"
    AssetKind kind = AssetKind::Record;
    uint32_t hash = 0;      // bigfile path hash (records); the section id (sections)
    uint64_t size = 0;      // stored bytes (records, project files); section data bytes (sections)
    std::string archive;    // "patch.000" | "bigfile.000" (records, sections: their DRM's) | "project"
    uint32_t specMask = 0;  // record specialisation mask
    uint32_t sector = 0;    // record sector (cache keys)
    int objectId = -1;      // objectlist.txt id (objects)
    size_t parent = SIZE_MAX; // sections: the DRM asset (AssetCatalog::assets() index) they were first found in
    uint32_t section = 0;     // sections: index in `parent`'s section table
    uint32_t uses = 0;      // sections: how many DRMs carry this (type, id); records: 0
    std::string source;     // where the name came from ("unitlist.txt", "objectlist.txt", "dependency of ...", "hash")
    std::string magic;      // records: their first bytes' kind once scanned ("CDRM", "FSB4", ...), "" unknown
    bool readOnly = true;   // original game data
};

// A DRM's header as the scan read it.
struct DrmSummary {
    uint64_t bytes = 0; // decompressed
    std::vector<std::string> dependencies;
    std::vector<cdc::DrmHeader::Entry> sections;
    std::array<uint32_t, 14> counts{}; // sections per cdc::SectionType
    std::string error;                 // the read failed (then the rest is empty)
};

class AssetCatalog {
public:
    AssetCatalog() = default;
    AssetCatalog(const AssetCatalog&) = delete;
    AssetCatalog& operator=(const AssetCatalog&) = delete;
    ~AssetCatalog() { stop(); }

    // The inventory of `bigfile` (named from objectlist.txt / unitlist.txt and the fixed paths; unnamed records by
    // hash) and the project directory's files (empty: none); starts the header scan. `bigfile` must outlive the scan
    // (stop()).
    void build(const cdc::BigfileSet& bigfile, const std::filesystem::path& projectDir = {});
    bool built() const { return bigfile_ != nullptr; }
    void stop(); // ends the scan thread (pending work is dropped)
    // Merges finished scans: DRMs named by dependencies, kinds, section assets. True when the inventory changed.
    bool poll();
    // Blocks until the scan has finished (tests), merging as it goes.
    void waitScan();
    bool scanning() const;
    size_t scanPending() const; // header / magic reads still queued or running
    // Reads this DRM's header next (the selection in the browser). False: not a DRM record of the install.
    bool request(std::string_view drmId);
    size_t headersRead() const { return summaries_.size(); }

    // The project's files again (assets/, generated/), e.g. after the project changed.
    void setProject(const std::filesystem::path& dir);
    const std::filesystem::path& projectDir() const { return projectDir_; }

    const std::vector<Asset>& assets() const { return assets_; }        // original data (indices stay valid)
    const std::vector<Asset>& projectFiles() const { return project_; } // the project's files (replaced by setProject)
    const Asset* find(std::string_view id) const;
    const DrmSummary* summary(std::string_view drmId) const; // nullptr: not read (yet)
    // DRMs whose dependency lists name this DRM (its asset name).
    std::vector<const Asset*> dependents(std::string_view drmId) const;
    // Section assets that came from this DRM (first seen there).
    std::vector<const Asset*> sectionsOf(std::string_view drmId) const;
    size_t count(AssetKind k) const { return counts_[size_t(k)]; }
    uint64_t revision() const { return revision_; } // +1 per change of the inventory
    // The bigfile archive an original asset (or a section's DRM) is read from; nullptr for project files.
    const cdc::Bigfile* archive(const Asset& a) const;
    const cdc::BigfileSet* bigfile() const { return bigfile_; }

    // Project files: references are project files (levels/*.json, other assets) whose text names the file's relative
    // path. Rename / remove refuse original assets, names with path separators, existing targets and (unless `force`)
    // referenced files. "" = done.
    std::vector<std::string> references(const Asset& a) const;
    std::string rename(std::string_view id, const std::string& newName, bool force = false);
    std::string remove(std::string_view id, bool force = false);

private:
    struct Job { // header: read the DRM header; else the record's magic
        size_t index;
        bool header;
        const cdc::Bigfile* archive;
        cdc::BigfileRecord record;
    };
    struct Done {
        size_t index;
        std::optional<DrmSummary> summary;
        std::string magic;
    };
    // Names the record `path` hashes to (nullptr: no such record): id, name, folder, kind, source.
    Asset* name(const std::string& path, std::string folder, AssetKind kind, std::string source, int objectId = -1);
    void addSections(size_t drm, const DrmSummary& s);
    void push(size_t index, bool header);
    void work(std::stop_token st);
    void index(Asset a);

    const cdc::BigfileSet* bigfile_ = nullptr;
    std::filesystem::path projectDir_;
    std::vector<Asset> assets_;
    std::unordered_map<std::string, size_t> byId_;
    std::unordered_map<uint32_t, size_t> byHash_;          // records by path hash (named or not)
    std::map<std::pair<uint8_t, uint32_t>, size_t> bySection_; // (section type, id) -> its asset
    std::unordered_map<size_t, DrmSummary> summaries_; // asset index -> its DRM header
    std::array<size_t, kAssetKinds> counts_{};
    uint64_t revision_ = 0;
    std::map<std::string, uint16_t> objectIds_; // objectlist.txt name (lower case) -> id

    mutable std::mutex m_;
    std::condition_variable_any cv_;
    std::deque<Job> headerJobs_, magicJobs_; // headers first
    std::vector<Done> done_;
    std::vector<std::pair<const cdc::Bigfile*, cdc::BigfileRecord>> records_; // per asset index (sections: none)
    std::set<std::pair<size_t, bool>> queued_;                                  // (asset index, header) given to the scan
    std::vector<Asset> project_;
    size_t busy_ = 0;
    std::jthread worker_;
};

// Lower-cases and puts "pc-w\\<name>.drm" around a DRM name ("L2_Puzzleroom" -> "pc-w\\l2_puzzleroom.drm").
std::string drmPath(std::string_view name);

} // namespace ou::edit
