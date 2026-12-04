// Content services: catalog upkeep, thumbnails, favourites / recent, asset actions (Content.hpp).
#include "editor/Content.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

#include <imgui_internal.h>

#include "editor/EditorContext.hpp"
#include "editor/Widgets.hpp"
#include "formats/Formats.hpp"
#include "render/Renderer.hpp"

namespace ou::editor {
namespace fs = std::filesystem;
using edit::Asset;
using edit::AssetKind;

namespace {

constexpr int kThumbVersion = 1; // bump when the thumbnail generator changes (cache keys)

uint64_t fnv64(std::string_view s, uint64_t h = 1469598103934665603ull) {
    for (const unsigned char c : s) h = (h ^ c) * 1099511628211ull;
    return h;
}

// `src` (w x h RGBA8) fitted into a kSize² box (aspect kept, transparent bars), box-filtered.
std::vector<uint8_t> fit(const std::vector<uint8_t>& src, uint32_t w, uint32_t h) {
    constexpr int N = Thumbnails::kSize;
    std::vector<uint8_t> out(size_t(N) * N * 4, 0);
    if (!w || !h) return out;
    const float s = float(N) / float(std::max(w, h));
    const int ow = std::max(1, int(float(w) * s)), oh = std::max(1, int(float(h) * s));
    const int ox = (N - ow) / 2, oy = (N - oh) / 2;
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x) {
            const uint32_t x0 = uint32_t(x) * w / uint32_t(ow), x1 = std::max(x0 + 1, uint32_t(x + 1) * w / uint32_t(ow));
            const uint32_t y0 = uint32_t(y) * h / uint32_t(oh), y1 = std::max(y0 + 1, uint32_t(y + 1) * h / uint32_t(oh));
            uint32_t acc[4] = {}, n = 0;
            for (uint32_t sy = y0; sy < y1; ++sy)
                for (uint32_t sx = x0; sx < x1; ++sx, ++n)
                    for (int c = 0; c < 4; ++c) acc[c] += src[(size_t(sy) * w + sx) * 4 + c];
            for (int c = 0; c < 4; ++c) out[(size_t(oy + y) * N + size_t(ox + x)) * 4 + c] = uint8_t(acc[c] / n);
        }
    return out;
}

std::vector<uint8_t> readCache(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    char magic[8];
    uint32_t n = 0;
    if (!f.read(magic, 8) || std::memcmp(magic, "OUTHUMB1", 8) != 0 || !f.read(reinterpret_cast<char*>(&n), 4) || n != Thumbnails::kSize) return {};
    std::vector<uint8_t> px(size_t(n) * n * 4);
    if (!f.read(reinterpret_cast<char*>(px.data()), std::streamsize(px.size()))) return {};
    return px;
}

void writeCache(const fs::path& p, const std::vector<uint8_t>& px) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.string() + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        const uint32_t n = Thumbnails::kSize;
        f.write("OUTHUMB1", 8).write(reinterpret_cast<const char*>(&n), 4).write(reinterpret_cast<const char*>(px.data()), std::streamsize(px.size()));
        if (!f) return fs::remove(tmp, ec), void();
    }
    fs::rename(tmp, p, ec);
}

} // namespace

// ---- Thumbnails -------------------------------------------------------------------------------------------------------

Thumbnails::Thumbnails() : cells_(size_t(kPerRow) * kPerRow) {
    atlas_ = IM_NEW(ImTextureData)();
    atlas_->Create(ImTextureFormat_RGBA32, kAtlas, kAtlas);
    atlas_->UseColors = true;
    ImGui::RegisterUserTexture(atlas_);
}

Thumbnails::~Thumbnails() {
    if (thread_.joinable()) thread_.request_stop(), thread_.join();
    ImGui::UnregisterUserTexture(atlas_); // its GPU copy went with the backend (shutdown before)
    IM_DELETE(atlas_);
}

std::string Thumbnails::unsupported(const edit::AssetCatalog& c, const Asset& a) {
    switch (a.kind) {
    case AssetKind::Object: case AssetKind::Drm: return "";
    case AssetKind::Texture: return a.parent != SIZE_MAX ? "" : "no DRM holds it";
    case AssetKind::Mesh:
        return a.parent != SIZE_MAX && c.assets()[a.parent].source != "hash" ? "" : "its DRM has no known name (formats::loadDrmScene reads by path)";
    case AssetKind::Unit: return "a unit is a whole level: open it in the viewport";
    case AssetKind::Material: return "materials have no stand-alone preview";
    case AssetKind::Animation: return "animations have no stand-alone preview";
    case AssetKind::Sound: return "sounds have no picture";
    case AssetKind::Record: return "not a DRM the engine decodes";
    case AssetKind::File: return "project files have no preview";
    }
    return "unknown";
}

std::string Thumbnails::key(const edit::AssetCatalog& c, const Asset& a) const {
    const Asset& rec = a.parent != SIZE_MAX ? c.assets()[a.parent] : a; // the record holding it
    char b[160];
    std::snprintf(b, sizeof b, "v%d|%d|%s|%u|%llu|%u|%u|%u|%d", kThumbVersion, kSize, rec.archive.c_str(), rec.sector,
                  static_cast<unsigned long long>(rec.size), unsigned(a.kind), a.section, a.hash, a.parent != SIZE_MAX);
    char out[20];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(fnv64(b)));
    return out;
}

Thumbnails::Job Thumbnails::job(const edit::AssetCatalog& c, const Asset& a) const {
    Job j{key(c, a), a.id, {}, a.kind, a.hash, a.section};
    if (a.kind == AssetKind::Object || a.kind == AssetKind::Drm) j.drm = a.id;
    if (a.parent != SIZE_MAX) {
        const Asset& drm = c.assets()[a.parent];
        j.drm = drm.id;
        j.archive = c.archive(a);
        if (j.archive)
            for (const auto& r : j.archive->find(drm.hash))
                if (r.sector == drm.sector) j.record = r;
    }
    return j;
}

Thumbnails::Result Thumbnails::work(const cdc::BigfileSet& bf, const Job& j) {
    Result r{j.key, std::nullopt, {}, {}};
    try {
        if (j.kind == AssetKind::Texture) {
            if (!j.archive || !j.record.size) return r.error = "its DRM record is missing", r;
            const cdc::Drm drm = cdc::parseDrm(j.archive->read(j.record));
            std::string why;
            const auto t = formats::decodeTexture(drm.sections.at(j.section), &why);
            if (!t || t->mips.empty()) return r.error = "texture not decoded: " + why, r;
            size_t m = 0; // the smallest mip still at least the thumbnail size
            while (m + 1 < t->mips.size() && std::max(t->mips[m + 1].width, t->mips[m + 1].height) >= uint32_t(kSize)) ++m;
            const auto& mip = t->mips[m];
            const auto bytes = t->cube ? std::span<const uint8_t>(mip.data).first(mip.data.size() / 6) : std::span<const uint8_t>(mip.data);
            r.rgba = fit(formats::toRgba8(t->format, mip.width, mip.height, bytes), mip.width, mip.height);
            return r;
        }
        scene::SceneData sc = formats::loadDrmScene(bf, j.drm);
        if (j.kind == AssetKind::Mesh) { // this render resource's meshes only (origin "<drm>#section <id> ...")
            const std::string tag = "#section " + std::to_string(j.sectionId) + " ";
            std::erase_if(sc.meshes, [&](const scene::MeshData& m) { return m.origin.find(tag) == std::string::npos; });
        }
        if (sc.meshes.empty()) return r.error = "no decodable mesh", r;
        r.scene = std::move(sc);
    } catch (const std::exception& e) {
        r.error = e.what();
    }
    return r;
}

void Thumbnails::worker(std::stop_token st, const cdc::BigfileSet* bf) {
    for (;;) {
        Job j;
        {
            std::unique_lock l(m_);
            if (!cv_.wait(l, st, [&] { return !jobs_.empty() && waitingScenes_ < kMaxWaitingScenes; })) return;
            j = std::move(jobs_.front());
            jobs_.pop_front();
        }
        Result r = work(*bf, j);
        std::scoped_lock l(m_);
        waitingScenes_ += r.scene.has_value();
        results_.push_back(std::move(r));
    }
}

std::vector<uint8_t> Thumbnails::finish(EditorContext& ctx, Result& r) {
    if (!r.scene) return std::move(r.rgba);
    render::Renderer& rd = *ctx.host->renderer;
    const render::Image img = rd.renderPreview(*r.scene, render::previewCamera(*r.scene, 1.0f), kSize, kSize, render::FrameOptions{});
    r.scene.reset();
    if (img.width != kSize || img.height != kSize) {
        r.error = "the renderer made no preview";
        return {};
    }
    std::vector<uint8_t> px(size_t(kSize) * kSize * 4);
    for (size_t i = 0; i < size_t(kSize) * kSize; ++i) px[i * 4] = img.rgb[i * 3], px[i * 4 + 1] = img.rgb[i * 3 + 1], px[i * 4 + 2] = img.rgb[i * 3 + 2], px[i * 4 + 3] = 255;
    ++rendered;
    return px;
}

void Thumbnails::store(const std::string& key, const std::vector<uint8_t>& rgba) {
    int cell = 0;
    if (const auto it = byKey_.find(key); it != byKey_.end()) cell = it->second;
    else {
        for (int i = 1; i < int(cells_.size()); ++i) // a free cell, else the least recently drawn
            if (cells_[i].used < cells_[cell].used) cell = i;
        if (!cells_[cell].key.empty()) byKey_.erase(cells_[cell].key);
        cells_[cell].key = key;
        byKey_[key] = cell;
    }
    cells_[cell].used = frame_;
    const int x = (cell % kPerRow) * kSize, y = (cell / kPerRow) * kSize;
    for (int row = 0; row < kSize; ++row)
        std::memcpy(atlas_->GetPixelsAt(x, y + row), rgba.data() + size_t(row) * kSize * 4, size_t(kSize) * 4);
    if (atlas_->Status == ImTextureStatus_OK || atlas_->Status == ImTextureStatus_WantUpdates) // else a full create comes
        ImTextureDataQueueUpload(atlas_, x, y, kSize, kSize);
}

fs::path Thumbnails::cacheFile(EditorContext& ctx, const Asset& a) const {
    if (!ctx.project) return {};
    return ctx.project->dir() / ".cache" / "thumbnails" / (key(content(ctx).catalog, a) + ".rgba");
}

std::string Thumbnails::error(EditorContext& ctx, const Asset& a) const {
    const auto it = errors_.find(key(content(ctx).catalog, a));
    return it != errors_.end() ? it->second : "";
}

std::optional<Thumbnails::View> Thumbnails::get(EditorContext& ctx, const Asset& a) {
    const auto& c = content(ctx).catalog;
    if (!unsupported(c, a).empty()) return std::nullopt;
    const std::string k = key(c, a);
    if (const auto it = byKey_.find(k); it != byKey_.end()) {
        cells_[it->second].used = frame_;
        const int x = (it->second % kPerRow) * kSize, y = (it->second / kPerRow) * kSize;
        return View{atlas_->GetTexRef(), ImVec2(float(x) / kAtlas, float(y) / kAtlas), ImVec2(float(x + kSize) / kAtlas, float(y + kSize) / kAtlas)};
    }
    if (errors_.contains(k) || requested_.contains(k) || !bigfile_) return std::nullopt;
    if (const fs::path p = cacheFile(ctx, a); !p.empty())
        if (auto px = readCache(p); !px.empty()) {
            ++cacheHits;
            store(k, px);
            return get(ctx, a);
        }
    requested_.insert(k);
    std::scoped_lock l(m_);
    jobs_.push_back(job(c, a));
    cv_.notify_one();
    return std::nullopt;
}

void Thumbnails::update(EditorContext& ctx, int budget) {
    ++frame_;
    if (!bigfile_ && ctx.host && ctx.host->bigfile) {
        bigfile_ = ctx.host->bigfile;
        thread_ = std::jthread([this, bf = bigfile_](std::stop_token st) { worker(st, bf); });
    }
    std::vector<Result> ready;
    {
        std::scoped_lock l(m_);
        ready.swap(results_);
    }
    size_t drawn = 0; // scenes leaving the queue: the worker may decode as many again
    std::vector<Result> later;
    for (auto& r : ready) {
        if (r.scene && budget-- <= 0) { // renderPreview blocks: a few per frame
            later.push_back(std::move(r));
            continue;
        }
        drawn += r.scene.has_value();
        const auto px = finish(ctx, r);
        requested_.erase(r.key);
        if (px.empty()) {
            ++failures;
            errors_[r.key] = r.error;
            continue;
        }
        store(r.key, px);
        if (ctx.project) writeCache(ctx.project->dir() / ".cache" / "thumbnails" / (r.key + ".rgba"), px);
    }
    std::scoped_lock l(m_);
    for (auto& r : later) results_.push_back(std::move(r));
    if (drawn) waitingScenes_ -= drawn, cv_.notify_one();
}

std::vector<uint8_t> Thumbnails::make(EditorContext& ctx, const Asset& a, std::string& error) {
    const auto& c = content(ctx).catalog;
    if (error = unsupported(c, a); !error.empty()) return {};
    const std::string k = key(c, a);
    std::vector<uint8_t> px;
    if (const fs::path p = cacheFile(ctx, a); !p.empty() && !(px = readCache(p)).empty()) {
        ++cacheHits;
    } else {
        Result r = work(*ctx.host->bigfile, job(c, a));
        px = finish(ctx, r);
        if (px.empty()) return error = r.error, px;
        if (!p.empty()) writeCache(p, px);
    }
    store(k, px);
    return px;
}

// ---- ContentServices --------------------------------------------------------------------------------------------------

ContentServices& content(EditorContext& ctx) {
    if (!ctx.content) ctx.content = std::make_shared<ContentServices>();
    return *ctx.content;
}

void ContentServices::update(EditorContext& ctx) {
    const fs::path dir = ctx.project ? ctx.project->dir() : fs::path();
    if (!catalog.built() && ctx.host && ctx.host->bigfile) catalog.build(*ctx.host->bigfile, dir);
    else if (catalog.built() && dir != catalog.projectDir()) catalog.setProject(dir);
    catalog.poll();
    thumbnails.update(ctx);
}

const Asset* ContentServices::at(AssetRef r) const {
    const auto& v = r.project ? catalog.projectFiles() : catalog.assets();
    return r.index < v.size() ? &v[r.index] : nullptr;
}

std::vector<AssetRef> ContentServices::query(EditorContext& ctx, const AssetQuery& q) const {
    std::vector<AssetRef> out;
    const auto keep = [&](const Asset& a) {
        return (q.kinds >> unsigned(a.kind) & 1) && (matches(a.name, q.search) || matches(a.id, q.search));
    };
    const auto ref = [&](const Asset* a) {
        const bool p = a->kind == AssetKind::File;
        const auto& v = p ? catalog.projectFiles() : catalog.assets();
        return AssetRef{p, uint32_t(a - v.data())};
    };
    if (q.folder == "Favourites" || q.folder == "Recent") {
        for (const auto& id : q.folder == "Recent" ? recent(ctx) : favourites(ctx))
            if (const Asset* a = catalog.find(id); a && keep(*a)) out.push_back(ref(a));
        return out; // in their own order
    }
    const auto inFolder = [&](const Asset& a) {
        return q.folder.empty() || (a.folder.starts_with(q.folder) && (a.folder.size() == q.folder.size() || a.folder[q.folder.size()] == '/'));
    };
    for (const auto* v : {&catalog.assets(), &catalog.projectFiles()})
        for (const auto& a : *v)
            if (inFolder(a) && keep(a)) out.push_back(ref(&a));
    const auto cmp = [&](AssetRef x, AssetRef y) {
        const Asset &a = *at(x), &b = *at(y);
        switch (q.sort) {
        case AssetQuery::Kind: if (a.kind != b.kind) return a.kind < b.kind; break;
        case AssetQuery::Size: if (a.size != b.size) return a.size > b.size; break;
        case AssetQuery::Uses: if (a.uses != b.uses) return a.uses > b.uses; break;
        case AssetQuery::Name: break;
        }
        return a.name < b.name;
    };
    std::ranges::stable_sort(out, cmp);
    return out;
}

bool ContentServices::favourite(EditorContext& ctx, const std::string& id) const {
    return std::ranges::contains(favourites(ctx), id);
}

std::vector<std::string> ContentServices::favourites(EditorContext& ctx) const {
    return ctx.prefs.get("/content/favourites", std::vector<std::string>{});
}

void ContentServices::setFavourite(EditorContext& ctx, const std::string& id, bool on) {
    auto f = favourites(ctx);
    std::erase(f, id);
    if (on) f.push_back(id);
    ctx.prefs.set("/content/favourites", f);
}

std::vector<std::string> ContentServices::recent(EditorContext& ctx) const {
    return ctx.prefs.get("/content/recent", std::vector<std::string>{});
}

void ContentServices::touch(EditorContext& ctx, const std::string& id) {
    auto r = recent(ctx);
    std::erase(r, id);
    r.insert(r.begin(), id);
    if (r.size() > 20) r.resize(20);
    ctx.prefs.set("/content/recent", r);
}

std::vector<edit::Key> ContentServices::references(EditorContext& ctx, const Asset& a) {
    std::vector<edit::Key> out;
    if (a.objectId < 0) return out;
    ctx.refreshInstances();
    for (const auto& in : ctx.instances.all())
        if (in.key.kind == edit::Kind::Intro && in.objectId == uint16_t(a.objectId)) out.push_back(in.key);
    return out;
}

std::string ContentServices::place(EditorContext& ctx, const Asset& a) {
    if (a.objectId < 0) return "only object assets (objectlist.txt) can be placed";
    if (std::string why = ctx.editBlocked(); !why.empty()) return why;
    const auto& u = ctx.host->world->currentUnit();
    const auto r = ctx.edits->create(u.data.name, uint16_t(a.objectId), {ctx.camera.pivot() - u.offset, glm::vec3(0), glm::vec3(1)});
    if (!ctx.report(r)) return r.error;
    if (!r.created.empty()) ctx.selection.select(r.created.front());
    content(ctx).touch(ctx, a.id);
    return "";
}

std::string ContentServices::open(EditorContext& ctx, const Asset& a) {
    if (a.kind != AssetKind::Unit) return "only level units open in the viewport";
    content(ctx).touch(ctx, a.id);
    ctx.openLevel(a.name);
    return "";
}

} // namespace ou::editor

namespace ou::editor {
std::string ContentServices::inspect(EditorContext& ctx, const Asset& a) {
    std::string why = inspector.open(ctx, a);
    if (!why.empty()) return why;
    inspectorFocus = true;
    if (Panel* p = ctx.panel("Asset Inspector")) p->visible = true;
    return why;
}
} // namespace ou::editor
