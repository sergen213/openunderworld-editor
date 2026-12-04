// Editor-test steps and probes for the Content Browser and the asset catalog (EditorTest.hpp lists them). Steps act
// through ContentServices as the panel does; assets are named by catalog id ("pc-w\\lara.drm", "texture:1234",
// "project:assets/x.txt").
#include <filesystem>
#include <fstream>
#include <set>

#include "editor/Content.hpp"
#include "editor/EditorContext.hpp"
#include "editor/ImportExport.hpp"
#include "edit/Project.hpp"
#include "edit/Commands.hpp"
#include <cstdio>
#include "editor/EditorApp.hpp"
#include "editor/TestModule.hpp"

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

static std::optional<std::string> contentStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    if (!d.starts_with("content-")) return std::nullopt;
    ContentServices& cs = content(ctx);
    cs.update(ctx);
    const std::string name = resolve(cs, s.value("asset", ""));
    const auto asset = [&]() -> const Asset* { return cs.catalog.find(name); };
    // ---- import / export (ImportExport.hpp) ----
    if (d == "content-import") {
        edit::ImportFrame f;
        f.scale = s.value("scale", f.scale), f.yUp = s.value("yUp", f.yUp);
        if (Panel* p = ctx.panel("Import / Export")) p->visible = true, cs.imports.focus = true;
        return importFile(ctx, std::filesystem::absolute(s.at("file").get<std::string>()), f, s.value("name", ""));
    }
    if (d == "content-reimport") return reimportAsset(ctx, s.at("key").get<std::string>());
    if (d == "content-place-model") {
        std::optional<glm::vec3> at;
        if (s.contains("position")) at = glm::vec3(s["position"][0].get<float>(), s["position"][1].get<float>(), s["position"][2].get<float>());
        glm::vec3 scale(s.value("scale", 1.0f));
        return placeModel(ctx, s.at("key").get<std::string>(), at, s.value("collide", false), scale);
    }
    if (d == "content-set-mesh") {
        if (!ctx.edits) return std::string("no project");
        const auto r = ctx.edits->setMesh(ctx.host->world->currentUnit().data.name, s.at("uid").get<int32_t>(), s.value("record", nlohmann::json()));
        return r.ok ? "" : r.error;
    }
    if (d == "content-export") return exportInspected(ctx, s.value("texture", -1), s.value("mip", size_t(0)));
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
    if (d == "content-refresh") return cs.catalog.setProject(ctx.project ? ctx.project->dir() : fs::path()), "";
    if (d == "content-write") { // a project file (paths relative to the open project)
        if (!ctx.project) return std::string("no project open");
        const fs::path p = ctx.project->dir() / s["path"].get<std::string>();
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
    if (d == "content-inspect") return cs.inspect(ctx, *a);
    if (d == "content-select") {
        cs.selected = a->id;
        cs.catalog.request(a->parent != SIZE_MAX ? cs.catalog.assets()[a->parent].id : a->id);
        return "";
    }
    if (d == "content-thumbnail") { // made now (blocking), from the project cache when there
        std::string why;
        const auto px = cs.thumbnails.make(ctx, *a, why);
        if (px.empty()) return "no thumbnail for " + name + ": " + why;
        size_t lit = 0;
        for (size_t i = 0; i < px.size(); i += 4) lit += std::memcmp(&px[i], px.data(), 4) != 0;
        thumbLit[a->id] = lit;
        return "";
    }
    if (d == "content-place") return ContentServices::place(ctx, *a);
    if (d == "content-open") return ContentServices::open(ctx, *a);
    if (d == "content-favourite") return cs.setFavourite(ctx, a->id, s.value("on", true)), "";
    if (d == "content-rename") return cs.catalog.rename(a->id, s["name"].get<std::string>(), s.value("force", false));
    if (d == "content-delete") return cs.catalog.remove(a->id, s.value("force", false));
    return "unknown content step " + d;
}

static std::optional<nlohmann::json> contentProbe(EditorContext& ctx, const std::string& name) {
    if (!name.starts_with("content.") && !name.starts_with("asset|")) return std::nullopt;
    ContentServices& cs = content(ctx);
    const Inspector& in = cs.inspector;
    if (name.starts_with("content.import.") || name.starts_with("content.export.") || name.starts_with("content.registry.")) {
        const ImportState& st = cs.imports;
        const std::string f = name.substr(name.find('.', 8) + 1);
        if (name.starts_with("content.import.")) {
            if (!st.last) return nullptr;
            if (f == "file") return st.last->file;
            if (f == "key") return st.last->key;
            if (f == "vertices") return st.last->vertices;
            if (f == "triangles") return st.last->triangles;
            if (f == "submeshes") return st.last->submeshes;
            if (f == "textures") return st.last->textures;
            if (f == "warnings") return st.last->warnings.size();
        } else if (name.starts_with("content.export.")) {
            if (!st.lastExport) return nullptr;
            if (f == "files") return st.lastExport->files.size();
            if (f == "meshes") return st.lastExport->meshes;
            if (f == "triangles") return st.lastExport->triangles;
            if (f == "textures") return st.lastExport->textures;
            if (f == "joints") return st.lastExport->joints;
        } else {
            edit::AssetRegistry* r = registry(ctx);
            if (!r) return nullptr;
            if (f == "count") return r->entries.size();
            // content.registry.<key>|history|kind|sha256|products (the key holds slashes: '|' separates the field)
            const size_t bar = f.rfind('|');
            if (bar == std::string::npos) return nullptr;
            const auto e = r->entries.find(f.substr(0, bar));
            if (e == r->entries.end()) return nullptr;
            const std::string g = f.substr(bar + 1);
            if (g == "history") return e->second.history.size();
            if (g == "kind") return e->second.kind;
            if (g == "sha256") return e->second.sha256;
            if (g == "products") return e->second.products.size();
            if (g == "productsExist") {
                for (const auto& p : e->second.products)
                    if (!std::filesystem::exists(r->project() / p)) return false;
                return true;
            }
        }
        return nullptr;
    }
    if (name == "content.projectMeshes") { // scene meshes of project meshes (formats::loadLevelScene " @project <uid>")
        if (!ctx.host->scene) return 0;
        return size_t(std::ranges::count_if(ctx.host->scene->meshes, [](const scene::MeshData& m) { return m.origin.find(" @project ") != std::string::npos; }));
    }
    if (name == "content.placedMeshes") { // placements of the current unit in the project
        if (!ctx.project || !ctx.host->world) return 0;
        const auto& docs = ctx.project->documents();
        const auto it = docs.find(ctx.host->world->currentUnit().data.name);
        return it == docs.end() ? 0 : it->second.section("meshes").size();
    }
    if (name.starts_with("content.ground|")) { // world collision under x|y|z (ray 3000 units down): the hit's z, null none
        std::vector<float> v;
        for (size_t at = 15; at <= name.size();) {
            const size_t bar = std::min(name.find('|', at), name.size());
            v.push_back(std::stof(name.substr(at, bar - at)));
            at = bar + 1;
        }
        if (v.size() != 3 || !ctx.host->world) return nullptr;
        const auto hit = ctx.host->world->collision().raycast({v[0], v[1], v[2]}, {0, 0, -1}, 3000);
        return hit ? nlohmann::json(hit->point.z) : nlohmann::json(nullptr);
    }
    if (name.starts_with("content.ppm|")) { // pixels of a PPM (P6, 8 bit) within `tol` of r,g,b: content.ppm|file|r,g,b|tol
        const size_t a = 12, b = name.find('|', a), c = name.find('|', b + 1);
        if (b == std::string::npos || c == std::string::npos) return nullptr;
        int rgb[3];
        if (std::sscanf(name.substr(b + 1, c - b - 1).c_str(), "%d,%d,%d", &rgb[0], &rgb[1], &rgb[2]) != 3) return nullptr;
        const int tol = std::stoi(name.substr(c + 1));
        std::ifstream f(name.substr(a, b - a), std::ios::binary);
        std::string magic;
        int w = 0, h = 0, max = 0;
        if (!(f >> magic >> w >> h >> max) || magic != "P6" || max != 255) return nullptr;
        f.get();
        std::vector<unsigned char> px(size_t(w) * size_t(h) * 3);
        if (!f.read(reinterpret_cast<char*>(px.data()), std::streamsize(px.size()))) return nullptr;
        size_t n = 0;
        for (size_t i = 0; i < px.size(); i += 3)
            n += std::abs(px[i] - rgb[0]) <= tol && std::abs(px[i + 1] - rgb[1]) <= tol && std::abs(px[i + 2] - rgb[2]) <= tol;
        return n;
    }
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
        if (f == "preview.lit") return in.previewLit(ctx);
        if (f == "overlayLines") return in.lastOverlayLines;
        if (f == "uvTriangles") return in.uvTriangles;
        if (f == "texture.id") return in.texture < 0 ? nlohmann::json(nullptr) : nlohmann::json(in.scene.textures[size_t(in.texture)].id);
        if (f == "texture.width" || f == "texture.height" || f == "texture.mips") {
            if (in.texture < 0) return nullptr;
            const auto& t = in.scene.textures[size_t(in.texture)];
            return f == "texture.mips" ? t.mips.size() : f == "texture.width" ? t.mips[0].width : t.mips[0].height;
        }
        if (f == "texture.gpu") return in.gpuUnavailable(ctx).empty();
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
    if (name == "content.shown") return cs.query(ctx, cs.browse).size(); // what the browser lists
    if (name == "content.thumbnails.rendered") return cs.thumbnails.rendered;
    if (name == "content.thumbnails.cacheHits") return cs.thumbnails.cacheHits;
    if (name == "content.favourites") return cs.favourites(ctx).size();
    if (name == "content.recent.first") return cs.recent(ctx).empty() ? "" : cs.recent(ctx).front();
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
    if (field == "references") return ContentServices::references(ctx, *a).size(); // instances in the loaded units
    if (field == "projectRefs") return cs.catalog.references(*a).size();
    if (field == "favourite") return cs.favourite(ctx, id);
    if (field == "thumbnail.lit") return thumbLit.contains(id) ? nlohmann::json(thumbLit[id]) : nlohmann::json(nullptr);
    if (field == "thumbnail.cached") {
        const fs::path p = cs.thumbnails.cacheFile(ctx, *a);
        return !p.empty() && fs::exists(p);
    }
    if (field == "selected") return cs.selected == id;
    return nullptr;
}

const TestModuleRegistration kContentTests{{.name = "content",
                                            .order = 300,
                                            .steps = {"content-wait", "content-browse", "content-select", "content-thumbnail",
                                                      "content-place", "content-open", "content-favourite", "content-rename",
                                                      "content-delete", "content-write", "content-refresh", "content-inspect",
                                                      "content-view", "content-import", "content-reimport",
                                                      "content-place-model", "content-set-mesh", "content-export"},
                                            .step = contentStep,
                                            .probe = contentProbe}};

} // namespace ou::editor
