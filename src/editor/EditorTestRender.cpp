// Editor-test steps and probes for rendering (EditorTest.hpp lists them): they act through the same functions the
// Rendering panel and the View Mode menu use.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

#include "editor/EditorContext.hpp"
#include "editor/RenderSettings.hpp"
#include "formats/Overrides.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

struct Ppm {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
};

std::optional<Ppm> readPpm(const std::string& path) { // binary P6, maxval 255 (HostContext::screenshot's)
    std::ifstream in(path, std::ios::binary);
    std::string magic;
    int maxval = 0;
    Ppm p;
    if (!(in >> magic >> p.w >> p.h >> maxval) || magic != "P6" || maxval != 255 || p.w <= 0 || p.h <= 0) return std::nullopt;
    in.get();
    p.rgb.resize(size_t(p.w) * size_t(p.h) * 3);
    if (!in.read(reinterpret_cast<char*>(p.rgb.data()), std::streamsize(p.rgb.size()))) return std::nullopt;
    return p;
}

// The viewport's pixels of the image: the scene rect the editor sent (the whole image without one).
struct Rect { int x0, y0, x1, y1; };
Rect sceneRect(const EditorContext& ctx, const Ppm& p) {
    if (!ctx.sceneRect) return {0, 0, p.w, p.h};
    const auto& r = *ctx.sceneRect;
    return {std::clamp(r.x, 0, p.w), std::clamp(r.y, 0, p.h), std::clamp(r.x + r.width, 0, p.w), std::clamp(r.y + r.height, 0, p.h)};
}

} // namespace

// The Lighting / Environment panels' functions (Lighting.hpp).
static std::optional<std::string> lightingTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    const edit::Key* p = ctx.selection.primary();
    const bool light = p && p->kind == edit::Kind::Light;
    if (d == "select-light") { // {"index": n} | {"pick": "brightest"}: a light of the current unit, selected and focused
        const std::string unit = ctx.host->world->currentUnit().data.name;
        std::optional<edit::Key> pick;
        float best = -1;
        for (const auto& r : loadedLights(ctx)) {
            if (r.key.unit != unit) continue;
            if (s.contains("index")) {
                if (r.key.id == s["index"].get<int64_t>()) pick = r.key;
                continue;
            }
            const float score = r.light.lit ? std::max({r.light.color[0], r.light.color[1], r.light.color[2]}) * r.light.radius : -1;
            if (score > best) best = score, pick = r.key;
        }
        if (!pick) return "no such light in " + unit;
        ctx.selection.select(*pick);
        if (s.value("focus", true)) ctx.focusSelection();
        return std::string();
    }
    if (d == "light-preview") { // {"off": bool} | {"solo": bool} (the primary light) | {"clear": true}
        if (s.value("clear", false)) return clearLightPreview(ctx), std::string();
        if (!light) return std::string("no light selected");
        if (s.contains("off")) setLightOff(ctx, *p, s["off"].get<bool>());
        if (s.contains("solo")) setSoloLight(ctx, s["solo"].get<bool>() ? std::optional(*p) : std::nullopt);
        return std::string();
    }
    if (d == "set-light") return light ? setLightField(ctx, *p, s["field"].get<std::string>(), s["value"]) : std::string("no light selected");
    if (d == "set-environment") { // {"field": "fogFar", "value": 4000} | {"reset": true}: the current unit's
        const std::string unit = ctx.host->world->currentUnit().data.name;
        if (s.value("reset", false)) return setEnvironmentField(ctx, unit, "", nullptr);
        return setEnvironmentField(ctx, unit, s["field"].get<std::string>(), s["value"]);
    }
    if (d == "environment-preview") { // the Environment panel's drag: {"field", "value"} over the unit's values | {"clear": true}
        auto& l = ctx.render.lighting;
        if (s.value("clear", false)) return l.preview.reset(), std::string();
        const std::string unit = ctx.host->world->currentUnit().data.name;
        const formats::Unit* u = effectiveUnit(ctx, unit);
        if (!u) return "no unit data for " + unit;
        auto j = environmentJson(formats::EnvironmentValues::of(u->environment));
        j[nlohmann::json::json_pointer("/" + s["field"].get<std::string>())] = s["value"];
        formats::UnitOverrides o; // back through the engine's reader: the same parse as a saved override
        try {
            o = formats::overridesFromJson(nlohmann::json{{"schema", "ou-unit-overrides"}, {"version", formats::kOverridesVersion}, {"unit", unit},
                                                          {"environment", {{"original", j}, {"values", j}}}}.dump()).second;
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
        l.preview = o.environment->values, l.previewUnit = unit;
        return std::string();
    }
    if (d == "light-shapes") { // {"mode": "off" | "selected" | "all"}
        const std::string m = s["mode"].get<std::string>();
        auto& sh = ctx.render.lighting.shapes;
        if (m == "off") sh = LightingState::Shapes::Off;
        else if (m == "selected") sh = LightingState::Shapes::Selected;
        else if (m == "all") sh = LightingState::Shapes::All;
        else return "unknown light-shapes mode " + m;
        return std::string();
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> lightingTestProbe(EditorContext& ctx, const std::string& n) {
    const auto pointer = [](const nlohmann::json& j, const std::string& p) -> nlohmann::json {
        const nlohmann::json::json_pointer ptr("/" + p);
        return j.contains(ptr) ? j.at(ptr) : nlohmann::json();
    };
    if (n == "lights.count") return loadedLights(ctx).size();
    if (n == "lights.off") return std::ranges::count_if(loadedLights(ctx), [&](const LightRow& r) { return lightOff(ctx, r.key); });
    if (n == "lights.shapeLines") return ctx.render.lighting.shapeLines;
    if (n.starts_with("light.")) { // the primary light as the project has it: light.radius, light.color/0, light.lit, light.off
        const edit::Key* p = ctx.selection.primary();
        if (!p || p->kind != edit::Kind::Light) return nlohmann::json();
        const auto rows = loadedLights(ctx);
        const auto it = std::ranges::find(rows, *p, &LightRow::key);
        if (it == rows.end()) return nlohmann::json();
        if (n == "light.off") return lightOff(ctx, *p);
        if (n == "light.flickerTable") return it->light.flicker.size() == 256;
        formats::UnitOverrides o;
        o.lights[0] = {formats::LightValues::of(it->light), formats::LightValues::of(it->light)};
        return pointer(nlohmann::json::parse(formats::overridesToJson("u", o))["lights"]["0"]["values"], n.substr(6));
    }
    if (n.starts_with("env.")) { // the current unit's environment as the project has it: env.fogFar, env.sunColor/0
        const formats::Unit* u = effectiveUnit(ctx, ctx.host->world->currentUnit().data.name);
        return u ? pointer(environmentJson(formats::EnvironmentValues::of(u->environment)), n.substr(4)) : nlohmann::json();
    }
    if (n.starts_with("look.")) { // the last frame's unit look (FrameOptions::unitLook, previews included)
        const auto& l = ctx.render.lighting.lastLook;
        return l ? pointer(environmentJson(*l), n.substr(5)) : nlohmann::json();
    }
    if (n.starts_with("savedEnv:")) { // savedEnv:<unit>:<pointer>: the saved project's environment override values
        const size_t colon = n.find(':', 9);
        if (!ctx.project || colon == std::string::npos) return nlohmann::json();
        const auto all = formats::loadOverrides(ctx.project->dir() / "levels");
        const auto u = all.find(n.substr(9, colon - 9));
        if (u == all.end() || !u->second.environment) return nlohmann::json();
        return pointer(environmentJson(u->second.environment->values), n.substr(colon + 1));
    }
    return std::nullopt;
}

static std::optional<std::string> renderTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
    if (d == "graphics") { // {"set": {"--rt": "full", ...}, "renderer": "opengl" | "vulkan" | "other"}
        config::GraphicsConfig g = currentGraphics(ctx);
        if (s.contains("set"))
            for (const auto& [flag, value] : s["set"].items())
                if (const auto why = setGraphicsFlag(g, flag, value.is_string() ? value.get<std::string>() : value.dump()); !why.empty()) return why;
        std::optional<std::string> renderer;
        if (s.contains("renderer")) {
            renderer = s["renderer"].get<std::string>();
            if (*renderer == "other") renderer = ctx.host->rendererName == "vulkan" ? "opengl" : "vulkan";
        }
        return applyGraphics(ctx, g, renderer);
    }
    if (d == "revert-graphics") {
        if (!ctx.render.startup) return std::string("no launch settings");
        if (auto why = applyGraphics(ctx, *ctx.render.startup, ctx.render.startupRenderer); !why.empty()) return why;
        applyBrightness(ctx, ctx.render.startupBrightness);
        return std::string();
    }
    if (d == "brightness") return applyBrightness(ctx, s["value"].get<float>()), std::string();
    if (d == "view-mode") {
        const auto v = render::parseDebugView(s["mode"].get<std::string>());
        if (!v) return "unknown view mode " + s["mode"].get<std::string>();
        if (s.contains("depthRange")) ctx.render.depthRange = s["depthRange"].get<float>();
        return ctx.commands.execute("view.mode-" + std::string(render::debugViewName(*v)), ctx);
    }
    if (d == "time-of-day") {
        if (ctx.host->timeOfDayHours() < 0) return std::string("no time of day applies here");
        ctx.host->setTimeOfDayHours(s["hours"].get<double>());
        return std::string();
    }
    if (d == "show-overlays") {
        auto& r = ctx.render;
        r.showCollision = s.value("collision", r.showCollision), r.showMarkup = s.value("markup", r.showMarkup);
        r.overlayRadius = s.value("radius", r.overlayRadius);
        saveViewPreferences(ctx);
        return std::string();
    }
    return lightingTestStep(ctx, d, s);
}

static std::optional<nlohmann::json> renderTestProbe(EditorContext& ctx, const std::string& n) {
    const auto& h = *ctx.host;
    if (n.starts_with("graphics.")) return graphicsFlagValue(*h.graphics, "--" + n.substr(9));
    if (n == "gfx.rt") return h.gfx->rt;
    if (n == "gfx.ao") return h.gfx->ao;
    if (n == "gfx.water") return h.gfx->water;
    if (n == "gfx.msaa") return h.gfx->msaa;
    if (n == "gfx.fsr") return h.gfx->fsr;
    if (n == "gfx.timeOfDay") return h.gfx->timeOfDay;
    if (n == "gfx.brightness") return h.gfx->brightness;
    if (n == "renderer") return h.rendererName;
    if (n == "renderer.initial") return h.rendererName == ctx.render.startupRenderer;
    if (n == "rt.supported") return h.renderer->rtStatus().supported;
    if (n == "rt.activeAsSupported") { const auto st = h.renderer->rtStatus(); return st.active == st.supported; }
    if (n == "rt.ao") return int(h.renderer->rtStatus().ao);
    if (n == "fsr.supported") return h.renderer->fsrSupported();
    if (n == "viewMode") return render::debugViewName(ctx.render.debugView);
    if (n.starts_with("viewMode.supported.")) {
        const auto v = render::parseDebugView(n.substr(19));
        return v ? nlohmann::json(h.renderer->supportsDebugView(*v)) : nlohmann::json();
    }
    if (n == "tod.hours") return h.timeOfDayHours();
    if (n == "overlay.collision") return ctx.render.collisionLines;
    if (n == "overlay.markup") return ctx.render.markupLines;
    if (n.starts_with("prefs:")) return ctx.prefs.get<nlohmann::json>(n.substr(6), nullptr);
    if (n.starts_with("image.mean:")) { // mean luminance (0..255) of the viewport in a screenshot
        const auto p = readPpm(n.substr(11));
        if (!p) return nlohmann::json();
        const Rect r = sceneRect(ctx, *p);
        double sum = 0;
        for (int y = r.y0; y < r.y1; ++y)
            for (int x = r.x0; x < r.x1; ++x) {
                const uint8_t* c = &p->rgb[(size_t(y) * size_t(p->w) + size_t(x)) * 3];
                sum += 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2];
            }
        const double count = double(r.x1 - r.x0) * double(r.y1 - r.y0);
        return count > 0 ? sum / count : 0.0;
    }
    if (n.starts_with("image.diff:")) { // mean absolute channel difference (0..255) of two screenshots' viewports
        std::string rest = n.substr(11);
        float f[4] = {0, 0, 1, 1}; // "@fx0,fy0,fx1,fy1": that part of the viewport only
        if (const size_t at = rest.find('@'); at != std::string::npos) {
            if (std::sscanf(rest.c_str() + at + 1, "%f,%f,%f,%f", &f[0], &f[1], &f[2], &f[3]) != 4) return nlohmann::json();
            rest.resize(at);
        }
        const size_t comma = rest.find(',');
        if (comma == std::string::npos) return nlohmann::json();
        const auto a = readPpm(rest.substr(0, comma)), b = readPpm(rest.substr(comma + 1));
        if (!a || !b || a->w != b->w || a->h != b->h) return nlohmann::json();
        const Rect v = sceneRect(ctx, *a);
        const auto at = [](int lo, int hi, float t) { return lo + int(float(hi - lo) * std::clamp(t, 0.0f, 1.0f)); };
        const Rect r{at(v.x0, v.x1, f[0]), at(v.y0, v.y1, f[1]), at(v.x0, v.x1, f[2]), at(v.y0, v.y1, f[3])};
        double sum = 0;
        for (int y = r.y0; y < r.y1; ++y)
            for (int x = r.x0; x < r.x1; ++x)
                for (int c = 0; c < 3; ++c) {
                    const size_t i = (size_t(y) * size_t(a->w) + size_t(x)) * 3 + size_t(c);
                    sum += std::abs(int(a->rgb[i]) - int(b->rgb[i]));
                }
        const double count = double(r.x1 - r.x0) * double(r.y1 - r.y0) * 3;
        return count > 0 ? sum / count : 0.0;
    }
    return lightingTestProbe(ctx, n);
}

static std::string renderCheck(const std::string& d, const nlohmann::json& s) {
    if (d == "graphics" && !(s.contains("set") && s["set"].is_object()) && !(s.contains("renderer") && s["renderer"].is_string()))
        return "graphics needs \"set\": {flag: value} and / or \"renderer\"";
    if (d == "brightness" && !(s.contains("value") && s["value"].is_number())) return "brightness needs \"value\"";
    if (d == "view-mode" && !(s.contains("mode") && s["mode"].is_string())) return "view-mode needs \"mode\" (lit, wireframe, ...)";
    if (d == "time-of-day" && !(s.contains("hours") && s["hours"].is_number())) return "time-of-day needs \"hours\"";
    if ((d == "set-light" || (d == "set-environment" && !s.value("reset", false)) || (d == "environment-preview" && !s.value("clear", false))) &&
        !(s.contains("field") && s["field"].is_string() && s.contains("value")))
        return d + " needs \"field\" and \"value\"";
    if (d == "light-shapes" && !(s.contains("mode") && s["mode"].is_string())) return "light-shapes needs \"mode\": off | selected | all";
    return "";
}

// Rendering, then lighting (renderTestStep falls through to lightingTestStep).
const TestModuleRegistration kRenderTests{{.name = "render",
                                           .order = 400,
                                           .steps = {"graphics", "revert-graphics", "brightness", "view-mode", "time-of-day",
                                                     "show-overlays", "select-light", "light-preview", "set-light",
                                                     "set-environment", "environment-preview", "light-shapes"},
                                           .step = renderTestStep,
                                           .probe = renderTestProbe,
                                           .check = renderCheck}};

} // namespace ou::editor
