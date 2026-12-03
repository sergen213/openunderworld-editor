// Lighting and environment editing (Lighting.hpp; docs/lighting.md).
#include "editor/Lighting.hpp"

#include <algorithm>
#include <cmath>

#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

void line(std::vector<render::DebugLine>& out, glm::vec3 a, glm::vec3 b, uint32_t c) { out.push_back({{a.x, a.y, a.z}, {b.x, b.y, b.z}, c}); }

// A circle of radius r about `c` in the plane spanned by u, v (unit vectors).
void ring(std::vector<render::DebugLine>& out, glm::vec3 c, glm::vec3 u, glm::vec3 v, float r, uint32_t col) {
    constexpr int kSeg = 32;
    for (int i = 0; i < kSeg; ++i) {
        const float a0 = 6.2831853f * float(i) / kSeg, a1 = 6.2831853f * float(i + 1) / kSeg;
        line(out, c + r * (std::cos(a0) * u + std::sin(a0) * v), c + r * (std::cos(a1) * u + std::sin(a1) * v), col);
    }
}

// The light's colour as a line colour (RGBA8 little-endian): its hue at full brightness; grey when it is off.
uint32_t lineColor(const scene::Light& l, bool off) {
    if (off) return 0xFF707070u;
    const glm::vec3 c(l.color[0], l.color[1], l.color[2]);
    const float m = std::max({c.x, c.y, c.z, 1e-6f});
    const glm::uvec3 b = glm::uvec3(glm::clamp(c / m, 0.0f, 1.0f) * 255.0f + 0.5f);
    return 0xFF000000u | b.x | b.y << 8 | b.z << 16;
}

void perpendicular(glm::vec3 d, glm::vec3& u, glm::vec3& v) {
    u = glm::normalize(glm::cross(d, std::abs(d.z) < 0.9f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0)));
    v = glm::cross(d, u);
}

} // namespace

const formats::Unit* effectiveUnit(EditorContext& ctx, const std::string& unit) {
    auto& s = ctx.render.lighting;
    if (s.unitsRevision != ctx.historyRevision || s.unitsProject != bool(ctx.project))
        s.units.clear(), s.unitsRevision = ctx.historyRevision, s.unitsProject = bool(ctx.project);
    auto& slot = s.units[unit];
    if (!slot) {
        if (!ctx.originals) ctx.originals = edit::originalUnits(*ctx.host->bigfile);
        auto u = ctx.edits ? ctx.edits->effectiveUnit(unit) : ctx.originals(unit);
        if (!u) return nullptr;
        slot = std::make_shared<const formats::Unit>(std::move(*u));
    }
    return slot.get();
}

std::vector<LightRow> loadedLights(EditorContext& ctx) {
    std::vector<LightRow> rows;
    for (const auto& lu : ctx.host->world->units()) {
        const formats::Unit* u = effectiveUnit(ctx, lu.data.name);
        if (!u) continue;
        for (size_t i = 0; i < u->environment.lights.size(); ++i) {
            const auto& l = u->environment.lights[i];
            rows.push_back({{lu.data.name, edit::Kind::Light, int64_t(i)}, l, glm::vec3(l.position[0], l.position[1], l.position[2]) + lu.offset});
        }
    }
    return rows;
}

nlohmann::json environmentJson(const formats::EnvironmentValues& v) {
    formats::UnitOverrides o;
    o.environment = formats::EnvironmentOverride{v, v};
    return nlohmann::json::parse(formats::overridesToJson("u", o))["environment"]["values"];
}

bool lightOff(const EditorContext& ctx, const edit::Key& k) {
    const auto& s = ctx.render.lighting;
    return s.disabled.contains(k) || (s.solo && *s.solo != k);
}

std::string setLightField(EditorContext& ctx, const edit::Key& k, std::string_view field, nlohmann::json value) {
    if (auto why = ctx.editBlocked(); !why.empty()) return why;
    const auto r = ctx.edits->setProperty(k, "values/" + std::string(field), std::move(value));
    return r.ok ? "" : r.error;
}

std::string setEnvironmentField(EditorContext& ctx, const std::string& unit, std::string_view field, nlohmann::json value) {
    if (auto why = ctx.editBlocked(); !why.empty()) return why;
    const auto r = ctx.edits->setEnvironment(unit, field, std::move(value));
    return r.ok ? "" : r.error;
}

void lightPreviewLayer(EditorContext& ctx, std::map<std::string, formats::UnitOverrides>& set) {
    const auto& s = ctx.render.lighting;
    if (s.disabled.empty() && !s.solo) return;
    std::map<std::string, std::vector<size_t>> off; // unit -> light indices
    for (const auto& k : s.disabled) off[k.unit].push_back(size_t(k.id));
    if (s.solo)
        for (const auto& lu : ctx.host->world->units())
            if (const formats::Unit* u = effectiveUnit(ctx, lu.data.name))
                for (size_t i = 0; i < u->environment.lights.size(); ++i)
                    if (edit::Key{lu.data.name, edit::Kind::Light, int64_t(i)} != *s.solo) off[lu.data.name].push_back(i);
    for (const auto& [unit, indices] : off) {
        std::optional<formats::Unit> orig; // the original records: what a new light override is made against
        auto& o = set[unit];
        for (const size_t i : indices) {
            if (const auto it = o.lights.find(i); it != o.lights.end()) {
                it->second.values.lit = false;
                continue;
            }
            if (!orig) orig = ctx.originals(unit);
            if (!orig || i >= orig->environment.lights.size()) continue;
            formats::LightOverride e;
            e.original = e.values = formats::LightValues::of(orig->environment.lights[i]);
            e.values.lit = false;
            o.lights[i] = e;
        }
    }
}

namespace {
void publishPreview(EditorContext& ctx) {
    auto set = ctx.project ? ctx.project->overrides() : std::map<std::string, formats::UnitOverrides>{};
    lightPreviewLayer(ctx, set);
    std::erase_if(set, [](const auto& e) { return e.second.empty(); });
    if (set.empty()) formats::clearUnitOverrides();
    else formats::setUnitOverrides(*ctx.host->bigfile, std::move(set));
    ctx.host->rebuildScene(); // the light lists are decoded with the scene
}
} // namespace

void setLightOff(EditorContext& ctx, const edit::Key& k, bool off) {
    auto& d = ctx.render.lighting.disabled;
    if (off ? !d.insert(k).second : !d.erase(k)) return;
    publishPreview(ctx);
}

void setSoloLight(EditorContext& ctx, std::optional<edit::Key> k) {
    if (ctx.render.lighting.solo == k) return;
    ctx.render.lighting.solo = std::move(k);
    publishPreview(ctx);
}

void clearLightPreview(EditorContext& ctx) {
    auto& s = ctx.render.lighting;
    if (s.disabled.empty() && !s.solo) return;
    s.disabled.clear(), s.solo.reset();
    publishPreview(ctx);
}

void lightShapeLines(EditorContext& ctx, std::vector<render::DebugLine>& out) {
    auto& s = ctx.render.lighting;
    const size_t before = out.size();
    if (s.shapes != LightingState::Shapes::Off)
        for (const LightRow& r : loadedLights(ctx)) {
            if (s.shapes == LightingState::Shapes::Selected && !ctx.selection.contains(r.key)) continue;
            const scene::Light& l = r.light;
            const uint32_t c = lineColor(l, !l.lit || lightOff(ctx, r.key));
            const glm::vec3 p = r.world;
            const glm::vec3 dir(l.direction[0], l.direction[1], l.direction[2]);
            if (l.type == 1 && glm::length(dir) > 1e-4f) { // spot: the outer cone to the range, the inner cone's rim, the arrow
                const glm::vec3 d = glm::normalize(dir);
                glm::vec3 u, v;
                perpendicular(d, u, v);
                for (const float cone : {l.coneOuter, l.coneInner}) {
                    if (cone <= 0) continue;
                    const float h = l.radius * std::cos(cone * 0.5f), rr = l.radius * std::sin(cone * 0.5f);
                    ring(out, p + d * h, u, v, rr, c);
                    if (cone == l.coneOuter)
                        for (int i = 0; i < 8; ++i) {
                            const float a = 6.2831853f * float(i) / 8;
                            line(out, p, p + d * h + rr * (std::cos(a) * u + std::sin(a) * v), c);
                        }
                }
                const float len = std::min(l.radius, 300.0f);
                line(out, p, p + d * len, c);
                line(out, p + d * len, p + d * len * 0.8f + u * len * 0.1f, c);
                line(out, p + d * len, p + d * len * 0.8f - u * len * 0.1f, c);
            } else { // point: its range as three great circles
                ring(out, p, {1, 0, 0}, {0, 1, 0}, l.radius, c);
                ring(out, p, {1, 0, 0}, {0, 0, 1}, l.radius, c);
                ring(out, p, {0, 1, 0}, {0, 0, 1}, l.radius, c);
            }
        }
    s.shapeLines = out.size() - before;
}

void environmentPreview(EditorContext& ctx, render::FrameOptions& fo) {
    auto& s = ctx.render.lighting;
    if (s.preview && fo.unitLook && ctx.host->world->currentUnit().data.name == s.previewUnit) {
        ctx.render.lookCopy = *fo.unitLook; // the look the game blended, with the dragged values over it
        s.preview->to(ctx.render.lookCopy);
        fo.unitLook = &ctx.render.lookCopy;
    }
    s.lastLook = fo.unitLook ? std::optional(formats::EnvironmentValues::of(*fo.unitLook)) : std::nullopt;
}

} // namespace ou::editor
