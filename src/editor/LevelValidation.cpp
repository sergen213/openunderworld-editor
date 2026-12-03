#include "editor/LevelValidation.hpp"

#include <algorithm>

#include "editor/EditorContext.hpp"
#include "formats/Formats.hpp"

namespace ou::editor {

const std::vector<edit::Issue>& validateLevel(EditorContext& ctx) {
    const game::World& w = *ctx.host->world;
    ctx.refreshInstances();
    if (ctx.edits) ctx.edits->flush();
    if (!ctx.originals) ctx.originals = edit::originalUnits(*ctx.host->bigfile);
    edit::ValidationInput in;
    in.instances = &ctx.instances.all();
    in.project = ctx.project ? &*ctx.project : nullptr;
    in.original = ctx.originals;
    for (const game::LoadedUnit& u : w.units()) {
        auto& uids = in.unitUids[u.data.name];
        if (u.data.drm)
            for (const auto& i : formats::parseUnit(*u.data.drm).intros) uids.push_back(i.uniqueId); // overrides applied
        const auto& v = u.data.col.vertices;
        if (v.empty()) continue;
        glm::vec3 lo(v[0]), hi(v[0]);
        for (const auto& p : v) lo = glm::min(lo, p), hi = glm::max(hi, p);
        in.unitBounds[u.data.name] = {lo + u.offset, hi + u.offset};
    }
    for (const auto& o : w.script().objects())
        if (!o.added.empty()) in.references[o.uid] = o.added;
    ctx.validation = edit::validate(in);
    ctx.validatedFrame = ctx.frames;
    std::fprintf(stderr, "ou-editor: validation: %zu error(s), %zu warning(s)\n",
                 size_t(std::ranges::count(ctx.validation, edit::Issue::Level::Error, &edit::Issue::level)),
                 size_t(std::ranges::count(ctx.validation, edit::Issue::Level::Warning, &edit::Issue::level)));
    return ctx.validation;
}

} // namespace ou::editor
