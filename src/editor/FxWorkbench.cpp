#include "editor/FxWorkbench.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include "app/game/EditorHooks.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {

std::string FxWorkbench::select(EditorContext& ctx, const std::string& objectName, std::optional<glm::mat4> where) {
    if (!ctx.host || !ctx.host->objectFx) return "the host has no effect library";
    if (previewing) stopPreview(ctx);
    auto fx = ctx.host->objectFx(objectName);
    object = objectName, at = where, original = fx;
    edited = fx ? std::make_shared<fx::ObjectFx>(*fx) : nullptr;
    tweaked = false;
    return fx ? "" : objectName + " has no effects (no event list or GenericFXObject in pc-w\\" + objectName + ".drm)";
}

std::string FxWorkbench::fromSelection(EditorContext& ctx) {
    const edit::Key* k = ctx.selection.primary();
    const edit::Instance* in = k ? ctx.instances.find(*k) : nullptr;
    if (!in) return "select an instance";
    if (in->typeName.empty()) return in->name + " is not an object instance";
    return select(ctx, in->typeName, in->world);
}

void FxWorkbench::resetTweaks() {
    if (original) edited = std::make_shared<fx::ObjectFx>(*original);
    tweaked = false;
}

int FxWorkbench::birthRecords() const {
    int n = 0;
    if (original)
        for (const auto& e : original->events) n += e.event == 0 && e.effect();
    return n;
}

std::string FxWorkbench::preview(EditorContext& ctx, int def) {
    if (ctx.mode != Mode::Edit) return "previews run in Edit mode (in Play / Simulate the world runs the effects)";
    if (!edited) return "no effects selected";
    if (!ctx.host->startBirth || !ctx.host->startDef || !ctx.host->tickEffects) return "the host has no effect preview hooks";
    if (previewing || live(ctx)) ctx.host->stopEffects(kOwner);
    const glm::mat4 m = at.value_or(glm::translate(glm::mat4(1), ctx.camera.pivot()));
    std::shared_ptr<const fx::ObjectFx> fx = edited;
    if (def < 0) {
        started = ctx.host->startBirth(fx, m, kOwner);
        if (!started) return object + " has no birth effects: preview its particle definitions one by one";
    } else {
        if (def >= int(edited->particles.size())) return "no particle definition " + std::to_string(def);
        started = ctx.host->startDef(fx, def, m, kOwner) ? 1 : 0;
        if (!started) return "particle definition " + std::to_string(def) + " did not start";
    }
    previewing = true, acc_ = 0, tail_ = 0;
    return "";
}

void FxWorkbench::stopPreview(EditorContext& ctx) {
    if (!previewing) return;
    if (ctx.host && ctx.host->stopEffects) ctx.host->stopEffects(kOwner);
    previewing = false, tail_ = 30; // live particles finish (stopOwner) while the editor still advances them
}

bool FxWorkbench::live(const EditorContext& ctx) const { return ctx.host && ctx.host->fx && ctx.host->fx->hasOwner(kOwner); }

void FxWorkbench::update(EditorContext& ctx, double dt) {
    if (ctx.mode != Mode::Edit) {
        previewing = false, tail_ = 0; // the world's ticks advance (and Stop clears) the effects
        return;
    }
    if (!previewing && tail_ <= 0) return;
    if (!previewing) {
        tail_ -= dt;
        if (tail_ <= 0 || !live(ctx)) {
            tail_ = 0;
            return;
        }
    }
    acc_ += dt;
    for (int n = 0; acc_ >= 1.0 / 60 && n < 4; ++n) acc_ -= 1.0 / 60, ctx.host->tickEffects(ctx.camera.position);
    if (acc_ > 1.0 / 60) acc_ = 0; // a slow frame drops the backlog instead of fast-forwarding
}

} // namespace ou::editor
