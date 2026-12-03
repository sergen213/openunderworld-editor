// Editor-test steps and probes for the Content Browser and the asset catalog (EditorTest.hpp lists them). Steps act
// through ContentServices as the panel does; assets are named by catalog id ("pc-w\\lara.drm", "texture:1234",
// "project:assets/x.txt").
#include <filesystem>
#include <fstream>
#include <set>

#include "editor/Content.hpp"
#include "editor/EditorApp.hpp"

namespace ou::editor {
namespace {

namespace fs = std::filesystem;
using edit::Asset;
using edit::AssetKind;

std::map<std::string, size_t> thumbLit; // asset id -> pixels of its last made thumbnail that differ from pixel (0, 0)

std::optional<AssetKind> kindByName(const std::string& n) {
    for (size_t k = 0; k < edit::kAssetKinds; ++k)
        if (n == edit::assetKindName(AssetKind(k))) return AssetKind(k);
    return std::nullopt;
}

// "<drm id>#<Kind>": the first section asset of that kind found in the DRM; else the id as is.
std::string resolve(const ContentServices& cs, const std::string& id) {
    const size_t hash = id.rfind('#');
    if (hash == std::string::npos) return id;
    const auto kind = kindByName(id.substr(hash + 1));
    for (const Asset* a : cs.catalog.sectionsOf(id.substr(0, hash)))
        if (kind && a->kind == *kind) return a->id;
    return id;
}

} // namespace

std::optional<std::string> EditorApp::contentStep(const std::string& d, const nlohmann::json& s) {
    if (!d.starts_with("content-")) return std::nullopt;
    ContentServices& cs = content(ctx_);
    cs.update(ctx_);
    const std::string name = resolve(cs, s.value("asset", ""));
    const auto asset = [&]() -> const Asset* { return cs.catalog.find(name); };
    if (d == "content-wait") { // the whole scan, or one DRM's header (read next), at most 120 s
        if (name.empty()) return cs.catalog.waitScan(), "";
        if (!cs.catalog.request(name)) return "no DRM record " + name;
        for (int i = 0; i < 12000 && !cs.catalog.summary(name); ++i) {
            cs.catalog.poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return cs.catalog.summary(name) ? "" : "header of " + name + " not read in 120 s";
    }
    if (d == "content-browse") { // the browser's query and view (its tab brought to the front)
        cs.focus = true;
        if (s.contains("folder")) cs.browse.folder = s["folder"];
        if (s.contains("search")) cs.browse.search = s["search"];
        if (s.contains("kinds")) {
            cs.browse.kinds = 0;
            for (const auto& k : s["kinds"]) {
                const auto kind = kindByName(k);
                if (!kind) return "unknown kind " + k.get<std::string>();
                cs.browse.kinds |= 1u << unsigned(*kind);
            }
        }
        if (s.contains("sort")) {
            static const char* const sorts[] = {"name", "kind", "size", "uses"};
            const auto it = std::ranges::find(sorts, s["sort"].get<std::string>());
            if (it == std::end(sorts)) return "unknown sort " + s["sort"].get<std::string>();
            cs.browse.sort = AssetQuery::Sort(it - std::begin(sorts));
        }
        if (s.contains("grid")) cs.grid = s["grid"];
        if (s.contains("tile")) cs.tile = s["tile"];
        return "";
    }
    if (d == "content-refresh") return cs.catalog.setProject(ctx_.project ? ctx_.project->dir() : fs::path()), "";
    if (d == "content-write") { // a project file (paths relative to the open project)
        if (!ctx_.project) return std::string("no project open");
        const fs::path p = ctx_.project->dir() / s["path"].get<std::string>();
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary) << s.value("text", "");
        return "";
    }
    Inspector& in = cs.inspector;
    if (d == "content-view") { // the Asset Inspector's view of the inspected asset
        if (!in.loaded()) return std::string("nothing inspected");
        auto& v = in.view;
        if (s.contains("tab")) in.tab = s["tab"];
        if (s.contains("mesh")) v.mesh = s["mesh"], in.frame();
        if (s.contains("yawDeg")) v.yaw = glm::radians(s["yawDeg"].get<float>());
        if (s.contains("pitchDeg")) v.pitch = glm::radians(s["pitchDeg"].get<float>());
        if (s.contains("zoom")) v.distance /= s["zoom"].get<float>();
        for (auto [k, f] : {std::pair("albedo", &v.albedo), std::pair("wireframe", &v.wireframe), std::pair("normals", &v.normals),
                            std::pair("tangents", &v.tangents), std::pair("bones", &v.bones), std::pair("collision", &v.collision),
                            std::pair("bounds", &v.bounds), std::pair("gpu", &in.gpu)})
            if (s.contains(k)) *f = s[k];
        if (s.contains("bone")) v.bone = s["bone"];
        if (s.contains("texture")) {
            const auto it = std::ranges::find(in.scene.textures, s["texture"].get<uint32_t>(), &scene::TextureData::id);
            if (it == in.scene.textures.end()) return "no texture " + s["texture"].dump() + " in the inspected asset";
            in.texture = int(it - in.scene.textures.begin());
        }
        if (s.contains("mip")) in.mip = s["mip"];
        if (s.contains("channels")) in.channels = s["channels"];
        if (s.contains("zoomTexture")) in.zoom = s["zoomTexture"];
        cs.inspectorFocus = true;
        return "";
    }
    const Asset* a = asset();
    if (!a) return "no asset " + name;
    if (d == "content-inspect") return cs.inspect(ctx_, *a);
    if (d == "content-select") {
        cs.selected = a->id;
        cs.catalog.request(a->parent != SIZE_MAX ? cs.catalog.assets()[a->parent].id : a->id);
        return "";
    }
    if (d == "content-thumbnail") { // made now (blocking), from the project cache when there
        std::string why;
        const auto px = cs.thumbnails.make(ctx_, *a, why);
        if (px.empty()) return "no thumbnail for " + name + ": " + why;
        size_t lit = 0;
        for (size_t i = 0; i < px.size(); i += 4) lit += std::memcmp(&px[i], px.data(), 4) != 0;
        thumbLit[a->id] = lit;
        return "";
    }
    if (d == "content-place") return ContentServices::place(ctx_, *a);
    if (d == "content-open") return ContentServices::open(ctx_, *a);
    if (d == "content-favourite") return cs.setFavourite(ctx_, a->id, s.value("on", true)), "";
    if (d == "content-rename") return cs.catalog.rename(a->id, s["name"].get<std::string>(), s.value("force", false));
    if (d == "content-delete") return cs.catalog.remove(a->id, s.value("force", false));
    return "unknown content step " + d;
}

std::optional<nlohmann::json> EditorApp::contentProbe(const std::string& name) {
    if (!name.starts_with("content.") && !name.starts_with("asset|")) return std::nullopt;
    ContentServices& cs = content(ctx_);
    const Inspector& in = cs.inspector;
    if (name.starts_with("content.inspect.")) {
        const std::string f = name.substr(16);
        size_t verts = 0, tris = 0, skinned = 0;
        for (const auto& st : in.stats) verts += st.vertices, tris += st.triangles, skinned += st.skinned;
        if (f == "asset") return in.assetId;
        if (f == "meshes") return in.scene.meshes.size();
        if (f == "vertices") return verts;
        if (f == "triangles") return tris;
        if (f == "skinnedMeshes") return skinned;
        if (f == "textures") return in.scene.textures.size();
        if (f == "bones") return in.scene.skeletons.empty() ? 0 : in.scene.skeletons[0].bones.size();
        if (f == "prims") return in.physics ? in.physics->prims.size() : 0;
        if (f == "issues") return in.totalIssues.total();
        if (f == "issues.degenerate") return in.totalIssues.degenerate;
        if (f == "issues.nonFinite") return in.totalIssues.nonFinite;
        if (f == "issues.unused") return in.totalIssues.unused;
        if (f == "issues.badIndices") return in.totalIssues.badIndices;
        if (f == "previews") return in.previews;
        if (f == "preview.lit") return in.previewLit;
        if (f == "overlayLines") return in.lastOverlayLines;
        if (f == "uvTriangles") return in.uvTriangles;
        if (f == "texture.id") return in.texture < 0 ? nlohmann::json(nullptr) : nlohmann::json(in.scene.textures[size_t(in.texture)].id);
        if (f == "texture.width" || f == "texture.height" || f == "texture.mips") {
            if (in.texture < 0) return nullptr;
            const auto& t = in.scene.textures[size_t(in.texture)];
            return f == "texture.mips" ? t.mips.size() : f == "texture.width" ? t.mips[0].width : t.mips[0].height;
        }
        if (f == "texture.gpu") return in.gpuUnavailable(ctx_).empty();
        if (f == "texture.distinct") { // distinct RGBA values in the selected mip (a real decode is not flat)
            uint32_t w, h;
            const auto& px = cs.inspector.texturePixels(w, h);
            std::set<uint32_t> seen;
            for (size_t i = 0; i + 3 < px.size() && seen.size() < 100000; i += 4) seen.insert(uint32_t(px[i]) | px[i + 1] << 8 | px[i + 2] << 16 | uint32_t(px[i + 3]) << 24);
            return seen.size();
        }
        return nullptr;
    }
    if (name == "content.headers") return cs.catalog.headersRead();
    if (name == "content.scanning") return cs.catalog.scanning();
    if (name == "content.shown") return cs.query(ctx_, cs.browse).size(); // what the browser lists
    if (name == "content.thumbnails.rendered") return cs.thumbnails.rendered;
    if (name == "content.thumbnails.cacheHits") return cs.thumbnails.cacheHits;
    if (name == "content.favourites") return cs.favourites(ctx_).size();
    if (name == "content.recent.first") return cs.recent(ctx_).empty() ? "" : cs.recent(ctx_).front();
    if (name.starts_with("content.count.")) { // assets of a kind
        const auto k = kindByName(name.substr(14));
        return k ? nlohmann::json(cs.catalog.count(*k)) : nlohmann::json(nullptr);
    }
    // asset|<id>|<field>
    const size_t bar = name.find('|', 6);
    if (bar == std::string::npos) return std::nullopt;
    const std::string id = resolve(cs, name.substr(6, bar - 6)), field = name.substr(bar + 1);
    const Asset* a = cs.catalog.find(id);
    if (field == "exists") return a != nullptr;
    if (!a) return nullptr;
    const edit::DrmSummary* sum = cs.catalog.summary(id);
    if (field == "kind") return edit::assetKindName(a->kind);
    if (field == "folder") return a->folder;
    if (field == "size") return a->size;
    if (field == "objectId") return a->objectId;
    if (field == "archive") return a->archive;
    if (field == "deps") return sum ? nlohmann::json(sum->dependencies.size()) : nlohmann::json(nullptr);
    if (field == "sections") return sum ? nlohmann::json(sum->sections.size()) : nlohmann::json(nullptr);
    if (field.starts_with("dep.")) return sum && std::ranges::find(sum->dependencies, field.substr(4)) != sum->dependencies.end();
    if (field == "dependents") return cs.catalog.dependents(id).size();
    if (field == "references") return ContentServices::references(ctx_, *a).size(); // instances in the loaded units
    if (field == "projectRefs") return cs.catalog.references(*a).size();
    if (field == "favourite") return cs.favourite(ctx_, id);
    if (field == "thumbnail.lit") return thumbLit.contains(id) ? nlohmann::json(thumbLit[id]) : nlohmann::json(nullptr);
    if (field == "thumbnail.cached") {
        const fs::path p = cs.thumbnails.cacheFile(ctx_, *a);
        return !p.empty() && fs::exists(p);
    }
    if (field == "selected") return cs.selected == id;
    return nullptr;
}

} // namespace ou::editor
