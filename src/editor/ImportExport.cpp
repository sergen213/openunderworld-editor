// Import / export in the editor (ImportExport.hpp).
#include "editor/ImportExport.hpp"

#include "editor/Content.hpp"
#include "editor/EditorContext.hpp"

#include <algorithm>

namespace ou::editor {

namespace fs = std::filesystem;

namespace {
std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}
} // namespace

void relistContent(EditorContext& ctx) {
    auto& c = content(ctx).catalog;
    if (ctx.project && c.built()) c.setProject(ctx.project->dir());
}

ImportState& importState(EditorContext& ctx) { return content(ctx).imports; }

edit::AssetRegistry* registry(EditorContext& ctx) {
    ImportState& s = importState(ctx);
    if (!ctx.project) {
        s.registry.reset(), s.dir.clear();
        return nullptr;
    }
    if (!s.registry || s.dir != ctx.project->dir()) {
        s.changed.clear(), s.dir = ctx.project->dir();
        try {
            s.registry = edit::AssetRegistry::load(s.dir);
        } catch (const std::exception& e) {
            ctx.notify.error(std::string("asset registry: ") + e.what());
            s.registry.reset();
            return nullptr;
        }
    }
    return &*s.registry;
}

std::string importFile(EditorContext& ctx, const fs::path& file, const edit::ImportFrame& frame, const std::string& name) {
    edit::AssetRegistry* r = registry(ctx);
    if (!r) return "open or create a project first: imports go into its assets/ and generated/ folders";
    const std::string ext = lower(file.extension().string());
    try {
        ImportState& s = importState(ctx);
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg") s.last = edit::importTexture(*r, file, name);
        else s.last = edit::importModel(*r, file, frame, name);
        s.changed.erase(s.last->key);
        for (const auto& w : s.last->warnings) ctx.notify.warn("import: " + w);
    } catch (const std::exception& e) {
        return e.what();
    }
    relistContent(ctx);
    return "";
}

std::string reimportAsset(EditorContext& ctx, const std::string& key) {
    edit::AssetRegistry* r = registry(ctx);
    if (!r) return "no project";
    try {
        importState(ctx).last = edit::reimport(*r, key);
    } catch (const std::exception& e) {
        return e.what();
    }
    importState(ctx).changed.erase(key);
    relistContent(ctx);
    // placements of this model show the new geometry after the unit is re-entered
    if (ctx.project && ctx.host->world)
        for (const auto& [unit, d] : ctx.project->documents())
            for (const auto& [k, rec] : d.section("meshes").items())
                if (rec.value("asset", "") == r->entries.at(key).products.at(0)) {
                    ctx.host->rebuildScene();
                    ctx.host->world->reenterUnit();
                    return "";
                }
    return "";
}

std::string placeModel(EditorContext& ctx, const std::string& key, std::optional<glm::vec3> at, bool collide, glm::vec3 scale) {
    if (std::string why = ctx.editBlocked(); !why.empty()) return why;
    edit::AssetRegistry* r = registry(ctx);
    const auto e = r ? r->entries.find(key) : decltype(r->entries.end()){};
    if (!r || e == r->entries.end() || e->second.kind != "model") return key + " is not an imported model";
    const auto& u = ctx.host->world->currentUnit();
    const auto res = ctx.edits->placeMesh(u.data.name, e->second.products.at(0), {at ? *at : ctx.camera.pivot() - u.offset, glm::vec3(0), scale}, collide);
    if (!ctx.report(res)) return res.error;
    return "";
}

std::string exportInspected(EditorContext& ctx, int texture, size_t mip) {
    edit::AssetRegistry* r = registry(ctx);
    if (!r) return "open or create a project first: exports go into its generated/export/ folder";
    Inspector& in = content(ctx).inspector;
    if (!in.loaded()) return "inspect an asset first (Content Browser > Inspect)";
    try {
        if (texture >= 0) {
            if (size_t(texture) >= in.scene.textures.size()) return "no texture " + std::to_string(texture);
            const fs::path p = edit::exportTexture(*r, in.scene.textures[size_t(texture)], in.assetId, mip);
            ctx.notify.info("exported " + p.string());
        } else {
            if (in.scene.meshes.empty()) return "the inspected asset has no mesh";
            auto& x = importState(ctx).lastExport = edit::exportModel(*r, in.scene, in.assetId);
            for (const auto& w : x->warnings) ctx.notify.warn("export: " + w);
            ctx.notify.info("exported " + x->files.front().string());
        }
    } catch (const std::exception& e) {
        return e.what();
    }
    relistContent(ctx);
    return "";
}

} // namespace ou::editor
