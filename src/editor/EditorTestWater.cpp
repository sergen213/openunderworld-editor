// Editor-test steps and probes for the Water and Materials panels (EditorTest.hpp lists them): they act through the same
// functions the panels use (Water.hpp, Materials.hpp).
#include <algorithm>
#include <optional>
#include <string>

#include "editor/EditorContext.hpp"
#include "editor/RenderSettings.hpp"
#include "render/Water.hpp"
#include "scene/Assets.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

std::optional<WaterRow> primaryWater(EditorContext& ctx) {
    const edit::Key* p = ctx.selection.primary();
    if (!p) return std::nullopt;
    for (auto& r : loadedWater(ctx))
        if (r.key == *p) return r;
    return std::nullopt;
}

nlohmann::json pointer(const nlohmann::json& j, const std::string& p) {
    const nlohmann::json::json_pointer ptr("/" + p);
    return j.contains(ptr) ? j.at(ptr) : nlohmann::json();
}

} // namespace

static std::optional<std::string> waterTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    if (d == "select-water") { // {"index": n} in the Water panel's order; "focus": false keeps the camera
        const auto rows = loadedWater(ctx);
        const size_t i = s.value("index", size_t(0));
        if (i >= rows.size()) return "no water volume " + std::to_string(i) + " (" + std::to_string(rows.size()) + " loaded)";
        ctx.selection.select(rows[i].key);
        if (s.value("focus", true)) ctx.focusSelection();
        return std::string();
    }
    if (d == "set-water") { // {"field": "depth", "value": 300} | {"reset": true}: the primary volume
        const auto r = primaryWater(ctx);
        if (!r) return std::string("no water volume selected");
        if (s.value("reset", false)) return setWaterField(ctx, *r, "", nullptr);
        if (s.contains("surface")) return setWaterField(ctx, *r, "depth", s["surface"].get<float>() - r->min.z); // the panel's Surface z
        return setWaterField(ctx, *r, s["field"].get<std::string>(), s["value"]);
    }
    if (d == "water-shapes") {
        const std::string m = s["mode"].get<std::string>();
        auto& sh = ctx.render.water.shapes;
        if (m == "off") sh = WaterViewState::Shapes::Off;
        else if (m == "selected") sh = WaterViewState::Shapes::Selected;
        else if (m == "all") sh = WaterViewState::Shapes::All;
        else return "unknown water-shapes mode " + m;
        return std::string();
    }
    if (d == "water-debug") { // {"view": 0..6}
        const int v = s["view"].get<int>();
        if (v < 0 || v >= render::kWaterDebugViews) return "water debug view out of range";
        if (v && !waterDebugUnavailable(ctx).empty()) return waterDebugUnavailable(ctx);
        ctx.render.water.debug = v;
        return std::string();
    }
    if (d == "select-material") { // {"index": n} | {"pick": "textured"}: a material with a 2D texture and a translated pixel shader
        const scene::SceneData* sc = ctx.host->scene;
        if (!sc) return std::string("no scene");
        auto& sel = ctx.render.materials.selected;
        if (s.contains("index")) {
            sel = s["index"].get<int>();
            return size_t(sel) < sc->materials.size() ? std::string() : std::string("no such material");
        }
        for (size_t i = 0; i < sc->materials.size(); ++i) {
            const auto& m = sc->materials[i];
            if (!m.pixelShader || !shaderInfo(ctx, m.pixelShader, false).translated) continue;
            for (const auto& smp : m.samplers)
                if (!scene::readsRenderTarget(smp) && materialImage(ctx, smp.textureId)) return sel = int(i), std::string();
        }
        return std::string("no textured translated material");
    }
    if (d == "validate-shader") { // {"stage": "vertex" | "pixel"}: the selected material's
        const scene::SceneData* sc = ctx.host->scene;
        const int sel = ctx.render.materials.selected;
        if (!sc || sel < 0 || size_t(sel) >= sc->materials.size()) return std::string("no material selected");
        const auto& m = sc->materials[size_t(sel)];
        const bool pixel = s.value("stage", std::string("pixel")) == "pixel";
        (void)validateShader(ctx, pixel ? m.pixelShader : m.vertexShader, !pixel && m.skinParams);
        return std::string();
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> waterTestProbe(EditorContext& ctx, const std::string& n) {
    if (n == "water.count") return loadedWater(ctx).size();
    if (n == "water.shapeLines") return ctx.render.water.shapeLines;
    if (n == "water.debug") return ctx.render.water.debug;
    if (n.starts_with("water.")) { // the primary volume: surface, bottom, half/0..2 (live markup), waves, flow, overridden,
        const auto r = primaryWater(ctx); // value/<pointer> (the project's values), original/<pointer> (the data's)
        if (!r) return nlohmann::json();
        const std::string f = n.substr(6);
        if (f == "surface") return r->max.z;
        if (f == "bottom") return r->min.z;
        if (f.starts_with("half/")) return r->half[std::stoi(f.substr(5)) % 3];
        if (f == "waves") return r->waves;
        if (f == "flow") return r->flow;
        if (f == "overridden") return r->overridden;
        if (f.starts_with("value/")) return r->values ? pointer(waterJson(*r->values), f.substr(6)) : nlohmann::json();
        if (f.starts_with("original/")) return r->original ? pointer(waterJson(*r->original), f.substr(9)) : nlohmann::json();
        if (f.starts_with("saved/")) { // the saved project's override of this volume (formats::loadOverrides of levels/)
            if (!ctx.project) return nlohmann::json();
            const auto all = formats::loadOverrides(ctx.project->dir() / "levels");
            const auto u = all.find(r->key.unit);
            if (u == all.end()) return nlohmann::json();
            const auto w = u->second.water.find(int32_t(r->key.id));
            return w == u->second.water.end() ? nlohmann::json() : pointer(waterJson(w->second.values), f.substr(6));
        }
        return std::nullopt;
    }
    const scene::SceneData* sc = ctx.host->scene;
    if (n == "materials.count") return sc ? sc->materials.size() : 0;
    if (n == "materials.translatedPs") { // materials whose pixel shader translates
        size_t c = 0;
        if (sc)
            for (const auto& m : sc->materials) c += m.pixelShader && shaderInfo(ctx, m.pixelShader, false).translated;
        return c;
    }
    if (n.starts_with("material.")) { // the selected material: id, images (samplers shown as UI images), vs.* / ps.*
        const int sel = ctx.render.materials.selected;
        if (!sc || sel < 0 || size_t(sel) >= sc->materials.size()) return nlohmann::json();
        const auto& m = sc->materials[size_t(sel)];
        const std::string f = n.substr(9);
        if (f == "id") return m.id;
        if (f == "images") {
            size_t c = 0;
            for (const auto& smp : m.samplers) c += !scene::readsRenderTarget(smp) && materialImage(ctx, smp.textureId);
            return c;
        }
        const bool pixel = f.starts_with("ps."), vertex = f.starts_with("vs.");
        if (!pixel && !vertex) return std::nullopt;
        const ShaderInfo& si = shaderInfo(ctx, pixel ? m.pixelShader : m.vertexShader, vertex && m.skinParams);
        const std::string g = f.substr(3);
        if (g == "translated") return si.translated;
        if (g == "glslLength") return si.glsl.size();
        if (g == "disassemblyLength") return si.disassembly.size();
        if (g == "validation") return si.validation ? nlohmann::json(*si.validation) : nlohmann::json();
        return std::nullopt;
    }
    return std::nullopt;
}

static std::string waterCheck(const std::string& d, const nlohmann::json& s) {
    if (d == "set-water" && !s.value("reset", false) && !s.contains("surface") && !(s.contains("field") && s["field"].is_string() && s.contains("value")))
        return "set-water needs \"field\" and \"value\" (or \"reset\": true)";
    if (d == "water-shapes" && !(s.contains("mode") && s["mode"].is_string())) return "water-shapes needs \"mode\": off | selected | all";
    if (d == "water-debug" && !(s.contains("view") && s["view"].is_number_integer())) return "water-debug needs \"view\": 0..6";
    return "";
}

const TestModuleRegistration kWaterTests{{.name = "water",
                                          .order = 410,
                                          .steps = {"select-water", "set-water", "water-shapes", "water-debug", "select-material",
                                                    "validate-shader"},
                                          .step = waterTestStep,
                                          .probe = waterTestProbe,
                                          .check = waterCheck}};

} // namespace ou::editor
