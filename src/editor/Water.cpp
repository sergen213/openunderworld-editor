// Water volume editing (Water.hpp; docs/water.md).
#include "editor/Water.hpp"

#include <algorithm>
#include <cmath>

#include "editor/EditorContext.hpp"
#include "editor/Lighting.hpp"
#include "render/Water.hpp"

namespace ou::editor {
namespace {

void line(std::vector<render::DebugLine>& out, glm::vec3 a, glm::vec3 b, uint32_t c) { out.push_back({{a.x, a.y, a.z}, {b.x, b.y, b.z}, c}); }

// The intro's own values: its data in the unit's DRM (the effective unit gives the data pointer).
std::optional<formats::WaterValues> originalWater(EditorContext& ctx, const game::LoadedUnit& lu, int32_t uid) {
    const formats::Unit* u = effectiveUnit(ctx, lu.data.name);
    if (!u || !lu.data.drm) return std::nullopt;
    const auto in = std::ranges::find(u->intros, uid, &formats::Intro::uniqueId);
    if (in == u->intros.end() || !in->data) return std::nullopt;
    const auto& sections = lu.data.drm->sections;
    if (in->data->section >= sections.size() || in->data->offset > sections[in->data->section].data.size()) return std::nullopt;
    return formats::WaterValues::read(std::span(sections[in->data->section].data).subspan(in->data->offset));
}

} // namespace

nlohmann::json waterJson(const formats::WaterValues& v) {
    formats::UnitOverrides o;
    o.water[0] = {v, v};
    return nlohmann::json::parse(formats::overridesToJson("u", o))["water"]["0"]["values"];
}

std::vector<WaterRow> loadedWater(EditorContext& ctx) {
    std::vector<WaterRow> rows;
    const auto& markup = ctx.host->world->collision().markup;
    for (const auto& lu : ctx.host->world->units()) {
        const size_t end = std::min(markup.size(), lu.markupBase + lu.data.col.markup.size());
        for (size_t i = lu.markupBase; i < end; ++i) {
            const auto& m = markup[i];
            if (m.type != 10 || m.points.size() < 5) continue;
            WaterRow r;
            r.key = {lu.data.name, edit::Kind::Intro, int64_t(m.id)};
            r.markup = i;
            r.min = m.points[0], r.max = m.points[1], r.centre = m.points[2], r.half = m.points[3];
            r.axis = {m.points[4].x, m.points[4].y};
            r.waves = m.points.size() >= 13 && std::ranges::any_of(m.points.begin() + 9, m.points.begin() + 13, [](glm::vec3 h) { return h.x != 0; });
            r.flow = m.points.size() > game::kWaterIds && m.points[game::kWaterFlow].x != 0;
            r.original = r.values = originalWater(ctx, lu, int32_t(m.id));
            if (const auto* doc = ctx.project ? ctx.project->find(lu.data.name) : nullptr) {
                const auto rec = doc->get("water", std::to_string(m.id));
                if (!rec.is_null()) try { // through the engine's reader: what findWater gets
                        const auto o = formats::overridesFromJson(nlohmann::json{{"schema", "ou-unit-overrides"}, {"version", formats::kOverridesVersion},
                                                                                {"unit", lu.data.name}, {"water", {{std::to_string(m.id), rec}}}}.dump());
                        r.values = o.second.water.begin()->second.values, r.overridden = true;
                    } catch (const std::exception&) {
                    }
            }
            rows.push_back(std::move(r));
        }
    }
    return rows;
}

std::string setWaterField(EditorContext& ctx, const WaterRow& row, std::string_view field, nlohmann::json value) {
    if (auto why = ctx.editBlocked(); !why.empty()) return why;
    if (!row.original) return "this volume's data cannot be read";
    const auto r = ctx.edits->setWater(row.key.unit, int32_t(row.key.id), waterJson(*row.original), field, std::move(value));
    return r.ok ? "" : r.error;
}

void waterShapeLines(EditorContext& ctx, std::vector<render::DebugLine>& out) {
    auto& s = ctx.render.water;
    const size_t before = out.size();
    if (s.shapes != WaterViewState::Shapes::Off)
        for (const WaterRow& r : loadedWater(ctx)) {
            if (s.shapes == WaterViewState::Shapes::Selected && !ctx.selection.contains(r.key)) continue;
            const glm::vec3 x(r.axis.x * r.half.x, r.axis.y * r.half.x, 0), y(-r.axis.y * r.half.y, r.axis.x * r.half.y, 0);
            const glm::vec3 c(r.centre.x, r.centre.y, 0);
            const glm::vec3 q[4] = {c - x - y, c + x - y, c + x + y, c - x + y};
            const float bottom = r.min.z, top = r.centre.z + r.half.z;
            const uint32_t box = 0xFFC08040u, surface = 0xFFFFE040u, current = 0xFF2090FFu; // blue, cyan, orange
            for (int i = 0; i < 4; ++i) {
                const glm::vec3 a = q[i], b = q[(i + 1) % 4];
                line(out, a + glm::vec3(0, 0, bottom), b + glm::vec3(0, 0, bottom), box);
                line(out, a + glm::vec3(0, 0, top), b + glm::vec3(0, 0, top), box);
                line(out, a + glm::vec3(0, 0, bottom), a + glm::vec3(0, 0, top), box);
                line(out, a + glm::vec3(0, 0, r.max.z), b + glm::vec3(0, 0, r.max.z), surface);
            }
            line(out, q[0] + glm::vec3(0, 0, r.max.z), q[2] + glm::vec3(0, 0, r.max.z), surface);
            line(out, q[1] + glm::vec3(0, 0, r.max.z), q[3] + glm::vec3(0, 0, r.max.z), surface);
            const auto& m = ctx.host->world->collision().markup[r.markup];
            if (r.flow) {
                const glm::vec3 a = m.points[game::kWaterSource], b = m.points[game::kWaterSink];
                const bool src = m.points[game::kWaterIds].x >= 1, snk = m.points[game::kWaterIds].y >= 1;
                if (src && snk) line(out, a, b, current);
                for (const auto& [p, on] : {std::pair{a, src}, {b, snk}})
                    if (on) line(out, p - glm::vec3(0, 0, 100), p + glm::vec3(0, 0, 100), current);
            }
        }
    s.shapeLines = out.size() - before;
}

std::string waterDebugUnavailable(const EditorContext& ctx) {
    return ctx.host->gfx->water == 1 ? "" : "Enhanced water only (Rendering > Water).";
}

void waterFrame(EditorContext& ctx, render::FrameOptions& fo) {
    const int d = ctx.render.water.debug;
    if (d > 0 && d < render::kWaterDebugViews && waterDebugUnavailable(ctx).empty()) fo.waterDebug = d;
}

} // namespace ou::editor
