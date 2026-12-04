// Content services (docs/content.md): the asset catalog (edit::AssetCatalog) bound to the engine's bigfile set and the
// open project, asset thumbnails, favourites and recent assets (preferences), and the asset actions the Content
// Browser and the editor test share (place, references, rename, delete).
//
// Thumbnails: object DRMs and meshes are drawn by Renderer::renderPreview (the DRM decoded by formats::loadDrmScene on a
// worker thread, the draw on the render thread from update(), a few per frame); textures are their own pixels
// (formats::decodeTexture + toRgba8 of the mip nearest the thumbnail size). They live in one Dear ImGui texture atlas
// (kAtlas², kSize² cells, least recently drawn evicted) and, with a project open, in <project>/.cache/thumbnails/
// keyed by a hash of the asset's identity in the install (record archive, sector, size, section), the generator
// version and the size.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include "edit/AssetCatalog.hpp"
#include "edit/Key.hpp"
#include "editor/ImportExport.hpp"
#include "editor/Inspector.hpp"
#include "scene/Assets.hpp"

namespace ou::editor {

struct EditorContext;

class Thumbnails {
public:
    static constexpr int kSize = 128, kAtlas = 2048, kPerRow = kAtlas / kSize;

    Thumbnails();
    ~Thumbnails(); // the Dear ImGui context must still exist (EditorApp::shutdown: after the backends, before it goes)
    Thumbnails(const Thumbnails&) = delete;
    Thumbnails& operator=(const Thumbnails&) = delete;

    // Why `a` has no thumbnail ("" = it can have one).
    static std::string unsupported(const edit::AssetCatalog& c, const edit::Asset& a);
    struct View {
        ImTextureRef texture;
        ImVec2 uv0, uv1;
    };
    // The thumbnail when it is ready; otherwise requests it (update() makes it). nullopt also for unsupported assets.
    std::optional<View> get(EditorContext& ctx, const edit::Asset& a);
    // The failure of a requested thumbnail ("" none).
    std::string error(EditorContext& ctx, const edit::Asset& a) const;
    // Per frame: cached files loaded, decoded scenes drawn (at most `budget` renderPreview calls), the atlas uploaded.
    void update(EditorContext& ctx, int budget = 2);
    // Blocking (tests): `a`'s thumbnail made now (from the disk cache when there), as RGBA8 kSize x kSize.
    std::vector<uint8_t> make(EditorContext& ctx, const edit::Asset& a, std::string& error);
    // <project>/.cache/thumbnails/<key>.rgba (empty without a project).
    std::filesystem::path cacheFile(EditorContext& ctx, const edit::Asset& a) const;

    size_t rendered = 0, cacheHits = 0, failures = 0; // since start
    size_t pending() const { return requested_.size(); } // requested, not made yet

private:
    struct Job {
        std::string key, id, drm; // drm: the DRM path loadDrmScene reads (objects, meshes)
        edit::AssetKind kind;
        uint32_t sectionId = 0, section = 0;
        const cdc::Bigfile* archive = nullptr; // textures: the DRM's record
        cdc::BigfileRecord record{};
    };
    struct Result {
        std::string key;
        std::optional<scene::SceneData> scene; // to draw
        std::vector<uint8_t> rgba;             // or ready pixels (kSize²)
        std::string error;
    };
    std::string key(const edit::AssetCatalog& c, const edit::Asset& a) const;
    Job job(const edit::AssetCatalog& c, const edit::Asset& a) const;
    static Result work(const cdc::BigfileSet& bf, const Job& j);
    std::vector<uint8_t> finish(EditorContext& ctx, Result& r); // draws a scene; "" pixels on failure (r.error)
    void store(const std::string& key, const std::vector<uint8_t>& rgba); // into an atlas cell
    void worker(std::stop_token st, const cdc::BigfileSet* bf);

    ImTextureData* atlas_ = nullptr;
    struct Cell {
        std::string key;
        uint64_t used = 0;
    };
    std::vector<Cell> cells_;
    std::map<std::string, int> byKey_;
    std::map<std::string, std::string> errors_; // key -> why it failed
    std::set<std::string> requested_;           // keys queued or in flight
    uint64_t frame_ = 0;

    const cdc::BigfileSet* bigfile_ = nullptr;
    std::mutex m_;
    std::condition_variable_any cv_;
    std::deque<Job> jobs_;
    std::vector<Result> results_;
    // Decoded scenes waiting for update()'s draw: the worker stops at this many (a DRM scene is tens of MB and the main
    // thread draws `budget` a frame; unbounded, a full listing's scenes piled up to hundreds of MB).
    static constexpr size_t kMaxWaitingScenes = 1;
    size_t waitingScenes_ = 0; // results_ holding a scene (under m_)
    std::jthread thread_;
};

// An entry of the catalog: an original asset (AssetCatalog::assets() index, stable) or a project file.
struct AssetRef {
    bool project = false;
    uint32_t index = 0;
};

// What the Content Browser lists.
struct AssetQuery {
    std::string folder;  // "" every folder; a folder and its subfolders; "Favourites"; "Recent"
    std::string search;  // case-insensitive, in the name or the id
    uint32_t kinds = ~0u; // bit per edit::AssetKind
    enum Sort : uint8_t { Name, Kind, Size, Uses } sort = Name;
};

struct ContentServices {
    edit::AssetCatalog catalog;
    Thumbnails thumbnails;
    // The browser's state (the panel draws it; the editor test drives it)
    AssetQuery browse;
    std::string selected; // asset id
    bool grid = true;
    float tile = 96;
    bool focus = false; // bring the browser's tab to the front on its next draw
    Inspector inspector;         // the Asset Inspector panel's asset
    bool inspectorFocus = false; // bring the inspector's tab to the front on its next draw
    ImportState imports;         // the Import / Export panel's registry and results

    const edit::Asset* at(AssetRef r) const; // nullptr: gone (a project file after a rescan)
    std::vector<AssetRef> query(EditorContext& ctx, const AssetQuery& q) const;

    // Builds the catalog on first use (the engine's bigfile set), follows the open project, merges the scan, makes
    // thumbnails. Once a frame while the Content Browser is shown (and by the editor test).
    void update(EditorContext& ctx);

    // Favourites and recent assets (preferences "/content/favourites", "/content/recent": asset ids).
    bool favourite(EditorContext& ctx, const std::string& id) const;
    void setFavourite(EditorContext& ctx, const std::string& id, bool on);
    std::vector<std::string> favourites(EditorContext& ctx) const;
    std::vector<std::string> recent(EditorContext& ctx) const;
    void touch(EditorContext& ctx, const std::string& id); // most recent first, 20 kept

    // The loaded units' instances of an object asset (its objectlist id).
    static std::vector<edit::Key> references(EditorContext& ctx, const edit::Asset& a);
    // A new instance of the object asset at the camera's orbit pivot in the current unit, selected ("" = placed).
    static std::string place(EditorContext& ctx, const edit::Asset& a);
    // Units open in the viewport (World::enterUnit); other assets cannot be opened ("" = opened).
    static std::string open(EditorContext& ctx, const edit::Asset& a);
    // Decodes the asset into the Asset Inspector and brings it to the front ("" = shown).
    std::string inspect(EditorContext& ctx, const edit::Asset& a);
};

ContentServices& content(EditorContext& ctx); // made on first use

} // namespace ou::editor
