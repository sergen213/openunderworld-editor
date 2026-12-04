#include "edit/AssetCatalog.hpp"

#include "formats/Formats.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace ou::edit {
namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string hex32(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08x", v);
    return b;
}

std::vector<std::string> lines(std::string_view text) {
    std::vector<std::string> out;
    for (size_t a = 0; a < text.size();) {
        size_t b = text.find('\n', a);
        if (b == std::string_view::npos) b = text.size();
        std::string l(text.substr(a, b - a));
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        out.push_back(std::move(l));
        a = b + 1;
    }
    return out;
}

// What a record's first bytes say it is (docs/formats/CONTAINERS.md §1.5).
std::string magicOf(std::span<const uint8_t> d) {
    if (d.size() >= 4 && std::memcmp(d.data(), "CDRM", 4) == 0) return "CDRM";
    if (d.size() >= 4 && d[0] == 19 && d[1] == 0 && d[2] == 0 && d[3] == 0) return "DRM";
    for (const char* m : {"FSB4", "Mus!", "!WAR"})
        if (d.size() >= 4 && std::memcmp(d.data(), m, 4) == 0) return m;
    if (d.size() >= 4 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') return "PNG";
    return "data";
}

std::string readText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

uint32_t fnv1a(std::string_view s) {
    uint32_t h = 2166136261u;
    for (const unsigned char c : s) h = (h ^ c) * 16777619u;
    return h;
}

} // namespace

const char* assetKindName(AssetKind k) {
    static constexpr const char* names[] = {"Unit", "Object", "DRM", "Texture", "Material", "Mesh", "Animation", "Sound", "Record", "File"};
    return names[size_t(k)];
}

std::optional<AssetKind> sectionAssetKind(cdc::SectionType t) {
    switch (t) {
    case cdc::SectionType::Texture: return AssetKind::Texture;
    case cdc::SectionType::Material: return AssetKind::Material;
    case cdc::SectionType::RenderResource: return AssetKind::Mesh;
    case cdc::SectionType::Animation: return AssetKind::Animation;
    case cdc::SectionType::Wave: return AssetKind::Sound;
    default: return std::nullopt;
    }
}

std::string drmPath(std::string_view name) { return "pc-w\\" + lower(std::string(name)) + ".drm"; }

void AssetCatalog::index(Asset a) {
    ++counts_[size_t(a.kind)];
    byId_[a.id] = assets_.size();
    assets_.push_back(std::move(a));
    records_.emplace_back(nullptr, cdc::BigfileRecord{});
}

Asset* AssetCatalog::name(const std::string& path, std::string folder, AssetKind kind, std::string source, int objectId) {
    const auto it = byHash_.find(cdc::pathHash(path));
    if (it == byHash_.end()) return nullptr;
    Asset& a = assets_[it->second];
    if (a.source != "hash") return &a; // named already (the first source wins)
    byId_.erase(a.id);
    --counts_[size_t(a.kind)];
    a.id = path;
    a.name = path.substr(path.rfind('\\') + 1);
    if (a.name.ends_with(".drm")) a.name.resize(a.name.size() - 4);
    a.folder = std::move(folder), a.kind = kind, a.source = std::move(source), a.objectId = objectId;
    ++counts_[size_t(kind)];
    byId_[a.id] = it->second;
    ++revision_;
    return &a;
}

void AssetCatalog::stop() {
    if (worker_.joinable()) worker_.request_stop(), worker_.join();
    std::scoped_lock l(m_);
    headerJobs_.clear(), magicJobs_.clear(), done_.clear();
    busy_ = 0;
}

void AssetCatalog::build(const cdc::BigfileSet& bigfile, const fs::path& projectDir) {
    stop();
    assets_.clear(), records_.clear(), byId_.clear(), byHash_.clear(), bySection_.clear(), summaries_.clear();
    queued_.clear(), objectIds_.clear(), counts_ = {};
    bigfile_ = &bigfile;
    // Every distinct hash once: the first archive in lookup order holding it (patch.000 first, as BigfileSet::read),
    // its record for the set's language mask (else its first).
    const uint32_t mask = bigfile.specMask();
    for (const auto& ar : bigfile.archives()) {
        const std::string arName = ar.path().filename().string();
        for (const auto& r : ar.records()) {
            if (byHash_.contains(r.hash)) continue;
            const auto all = ar.find(r.hash);
            const auto pick = std::ranges::find_if(all, [&](const cdc::BigfileRecord& c) { return (c.specMask & mask) == mask; });
            const cdc::BigfileRecord& rec = pick != all.end() ? *pick : all.front();
            Asset a;
            a.id = a.name = hex32(r.hash);
            a.folder = "Bigfile/Unnamed", a.kind = AssetKind::Record, a.hash = r.hash, a.size = rec.size;
            a.archive = arName, a.specMask = rec.specMask, a.sector = rec.sector, a.source = "hash";
            byHash_[r.hash] = assets_.size();
            index(std::move(a));
            records_.back() = {&ar, rec};
        }
    }
    for (const char* p : {"\\tr8\\pc-w\\objectlist.txt", "\\tr8\\pc-w\\unitlist.txt", "\\tr8\\pc-w\\objlist.dat", "pc-w\\local\\locals.bin",
                          "pc-w\\padshock\\padshocklib.tfb"})
        name(p, "Bigfile/Data", AssetKind::Record, "tru.exe path");
    if (const auto list = bigfile.read("\\tr8\\pc-w\\objectlist.txt"))
        for (const auto& [id, n] : formats::parseObjectList({reinterpret_cast<const char*>(list->data()), list->size()})) {
            objectIds_[n] = id;
            name(drmPath(n), "Objects", AssetKind::Object, "objectlist.txt", id);
        }
    if (const auto list = bigfile.read("\\tr8\\pc-w\\unitlist.txt")) { // "<count>" then "levels\\l1\\l1_baldrs_hall" lines
        const auto ls = lines({reinterpret_cast<const char*>(list->data()), list->size()});
        for (size_t i = 1; i < ls.size(); ++i) {
            if (ls[i].empty()) continue;
            std::string folder = "Levels";
            const size_t last = ls[i].rfind('\\');
            for (size_t a = 0, b; last != std::string::npos && a < last; a = b + 1) {
                b = ls[i].find('\\', a);
                if (const std::string part = lower(ls[i].substr(a, b - a)); part != "levels") folder += "/" + part;
            }
            name(drmPath(ls[i].substr(last == std::string::npos ? 0 : last + 1)), std::move(folder), AssetKind::Unit, "unitlist.txt");
        }
    }
    // the scan: named DRM headers in disk order, then the magic of every unnamed record
    std::vector<size_t> order(assets_.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::ranges::sort(order, {}, [&](size_t i) { return std::pair(records_[i].first, records_[i].second.sector); });
    for (const size_t i : order)
        if (assets_[i].kind == AssetKind::Unit || assets_[i].kind == AssetKind::Object) push(i, true);
    for (const size_t i : order)
        if (assets_[i].source == "hash") push(i, false);
    setProject(projectDir);
    ++revision_;
    worker_ = std::jthread([this](std::stop_token st) { work(st); });
}

void AssetCatalog::push(size_t i, bool header) {
    if (!records_[i].first || !queued_.insert({i, header}).second) return;
    std::scoped_lock l(m_);
    (header ? headerJobs_ : magicJobs_).push_back({i, header, records_[i].first, records_[i].second});
    cv_.notify_one();
}

void AssetCatalog::work(std::stop_token st) {
    for (;;) {
        Job j;
        {
            std::unique_lock l(m_);
            if (!cv_.wait(l, st, [&] { return !headerJobs_.empty() || !magicJobs_.empty(); })) return; // stop requested
            auto& q = headerJobs_.empty() ? magicJobs_ : headerJobs_;
            j = q.front(), q.pop_front(), ++busy_;
        }
        Done d{j.index, std::nullopt, {}};
        try {
            if (j.header) {
                const cdc::DrmHeader h = cdc::readDrmHeader(*j.archive, j.record);
                DrmSummary s;
                s.bytes = h.bytes, s.dependencies = h.dependencies, s.sections = h.sections;
                for (const auto& e : h.sections)
                    if (size_t(e.type) < s.counts.size()) ++s.counts[size_t(e.type)];
                d.summary = std::move(s);
            } else {
                d.magic = magicOf(j.archive->read(j.record, 0, 4));
            }
        } catch (const std::exception& e) { // cdc::FormatError, a failed read
            if (j.header) d.summary = DrmSummary{.error = e.what()};
            else d.magic = "unreadable";
        }
        std::scoped_lock l(m_);
        done_.push_back(std::move(d));
        --busy_;
    }
}

bool AssetCatalog::poll() {
    std::vector<Done> done;
    {
        std::scoped_lock l(m_);
        done.swap(done_);
    }
    if (done.empty()) return false;
    static const char* const kFolders[] = {"", "", "", "Textures", "Materials", "Meshes", "Animations", "Sounds"};
    for (auto& d : done) {
        if (!d.magic.empty()) {
            Asset& a = assets_[d.index];
            a.magic = d.magic;
            if (a.source == "hash") a.folder = "Bigfile/Unnamed/" + d.magic;
            if (d.magic == "CDRM" || d.magic == "DRM") push(d.index, true);
        }
        if (!d.summary || summaries_.contains(d.index)) continue; // a requested header read twice
        const DrmSummary& s = summaries_[d.index] = std::move(*d.summary);
        for (const auto& dep : s.dependencies) { // name the records the dependency list names, then read their headers
            const auto o = objectIds_.find(lower(dep));
            const Asset* n = o != objectIds_.end()
                                 ? name(drmPath(dep), "Objects", AssetKind::Object, "objectlist.txt", o->second)
                                 : name(drmPath(dep), "Other DRMs", AssetKind::Drm, "dependency of " + assets_[d.index].name);
            if (n) push(size_t(n - assets_.data()), true);
        }
        for (uint32_t i = 0; i < s.sections.size(); ++i) {
            const auto& e = s.sections[i];
            const auto kind = sectionAssetKind(e.type);
            if (!kind) continue;
            const auto key = std::pair(uint8_t(e.type), e.id);
            if (const auto it = bySection_.find(key); it != bySection_.end()) {
                ++assets_[it->second].uses;
                continue;
            }
            Asset a;
            a.id = std::string(cdc::sectionTypeName(e.type)) + ":" + std::to_string(e.id);
            a.name = std::string(cdc::sectionTypeName(e.type)) + " " + std::to_string(e.id);
            a.folder = kFolders[size_t(*kind)], a.kind = *kind, a.hash = e.id, a.size = e.size;
            a.archive = assets_[d.index].archive, a.specMask = e.specMask, a.parent = d.index, a.section = i, a.uses = 1;
            a.source = "section of " + assets_[d.index].name;
            bySection_[key] = assets_.size();
            index(std::move(a));
        }
    }
    ++revision_;
    return true;
}

bool AssetCatalog::request(std::string_view drmId) {
    const auto it = byId_.find(std::string(drmId));
    if (it == byId_.end() || !records_[it->second].first) return false;
    if (summaries_.contains(it->second)) return true;
    queued_.insert({it->second, true});
    std::scoped_lock l(m_);
    std::erase_if(headerJobs_, [&](const Job& j) { return j.index == it->second; });
    headerJobs_.push_front({it->second, true, records_[it->second].first, records_[it->second].second});
    cv_.notify_one();
    return true;
}

bool AssetCatalog::scanning() const {
    std::scoped_lock l(m_);
    return !headerJobs_.empty() || !magicJobs_.empty() || busy_ || !done_.empty();
}

size_t AssetCatalog::scanPending() const {
    std::scoped_lock l(m_);
    return headerJobs_.size() + magicJobs_.size() + busy_;
}

void AssetCatalog::waitScan() {
    while (scanning()) {
        poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    poll();
}

const Asset* AssetCatalog::find(std::string_view id) const {
    if (id.starts_with("project:")) {
        const auto it = std::ranges::find(project_, id, &Asset::id);
        return it != project_.end() ? &*it : nullptr;
    }
    const auto it = byId_.find(std::string(id));
    return it != byId_.end() ? &assets_[it->second] : nullptr;
}

const DrmSummary* AssetCatalog::summary(std::string_view drmId) const {
    const auto it = byId_.find(std::string(drmId));
    if (it == byId_.end()) return nullptr;
    const auto s = summaries_.find(it->second);
    return s != summaries_.end() ? &s->second : nullptr;
}

std::vector<const Asset*> AssetCatalog::dependents(std::string_view drmId) const {
    std::vector<const Asset*> out;
    for (const auto& [i, s] : summaries_)
        if (std::ranges::any_of(s.dependencies, [&](const std::string& d) { return drmPath(d) == drmId; })) out.push_back(&assets_[i]);
    std::ranges::sort(out, {}, &Asset::name);
    return out;
}

std::vector<const Asset*> AssetCatalog::sectionsOf(std::string_view drmId) const {
    std::vector<const Asset*> out;
    const auto it = byId_.find(std::string(drmId));
    if (it == byId_.end()) return out;
    for (const auto& a : assets_)
        if (a.parent == it->second) out.push_back(&a);
    return out;
}

const cdc::Bigfile* AssetCatalog::archive(const Asset& a) const {
    if (a.kind == AssetKind::File) return nullptr;
    const auto it = byId_.find(a.id);
    if (it == byId_.end()) return nullptr;
    const size_t i = a.parent != SIZE_MAX ? a.parent : it->second;
    return records_[i].first;
}

// ---- project files ----------------------------------------------------------------------------------------------------

void AssetCatalog::setProject(const fs::path& dir) {
    projectDir_ = dir;
    counts_[size_t(AssetKind::File)] = 0;
    project_.clear();
    ++revision_;
    if (dir.empty()) return;
    for (const char* top : {"assets", "generated"}) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(dir / top, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file()) continue;
            const fs::path rel = fs::relative(it->path(), dir);
            Asset a;
            a.id = "project:" + rel.generic_string();
            a.name = rel.filename().string();
            a.folder = "Project/" + rel.parent_path().generic_string();
            a.kind = AssetKind::File, a.size = it->file_size(), a.archive = "project", a.source = "project", a.readOnly = false;
            if (a.size <= (64u << 20)) a.hash = fnv1a(readText(it->path()));
            project_.push_back(std::move(a));
        }
    }
    std::ranges::sort(project_, {}, &Asset::id);
    counts_[size_t(AssetKind::File)] = project_.size();
}

std::vector<std::string> AssetCatalog::references(const Asset& a) const {
    std::vector<std::string> out;
    if (a.kind != AssetKind::File || projectDir_.empty()) return out;
    const std::string rel = a.id.substr(8);
    std::error_code ec;
    for (fs::recursive_directory_iterator it(projectDir_, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path r = fs::relative(it->path(), projectDir_);
        const std::string top = r.begin()->string();
        if (it->is_directory() && (top == ".cache" || top == ".autosave" || top == ".git")) {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file() || r.generic_string() == rel || it->file_size() > (16u << 20)) continue;
        if (readText(it->path()).find(rel) != std::string::npos) out.push_back(r.generic_string());
    }
    std::ranges::sort(out);
    return out;
}

std::string AssetCatalog::rename(std::string_view id, const std::string& newName, bool force) {
    const Asset* a = find(id);
    if (!a) return "no asset " + std::string(id);
    if (a->readOnly) return "original game data is read only";
    if (newName.empty() || newName == "." || newName == ".." || newName.find_first_of("/\\") != std::string::npos)
        return "a file name without path separators is needed";
    const fs::path from = projectDir_ / a->id.substr(8), to = from.parent_path() / newName;
    if (fs::exists(to)) return to.filename().string() + " exists already";
    if (const auto refs = references(*a); !refs.empty() && !force)
        return "referenced by " + std::to_string(refs.size()) + " project file(s), first " + refs.front();
    std::error_code ec;
    fs::rename(from, to, ec);
    if (ec) return "rename failed: " + ec.message();
    setProject(projectDir_);
    return "";
}

std::string AssetCatalog::remove(std::string_view id, bool force) {
    const Asset* a = find(id);
    if (!a) return "no asset " + std::string(id);
    if (a->readOnly) return "original game data is read only";
    if (const auto refs = references(*a); !refs.empty() && !force)
        return "referenced by " + std::to_string(refs.size()) + " project file(s), first " + refs.front();
    std::error_code ec;
    fs::remove(projectDir_ / a->id.substr(8), ec);
    if (ec) return "delete failed: " + ec.message();
    setProject(projectDir_);
    return "";
}

} // namespace ou::edit
