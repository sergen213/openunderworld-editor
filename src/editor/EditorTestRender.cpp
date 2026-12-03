// Editor-test steps and probes for rendering (EditorTest.hpp lists them): they act through the same functions the
// Rendering panel and the View Mode menu use.
#include <cmath>
#include <fstream>

#include "editor/EditorContext.hpp"
#include "editor/RenderSettings.hpp"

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

std::optional<std::string> renderTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s) {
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
    return std::nullopt;
}

std::optional<nlohmann::json> renderTestProbe(EditorContext& ctx, const std::string& n) {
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
        const std::string rest = n.substr(11);
        const size_t comma = rest.find(',');
        if (comma == std::string::npos) return nlohmann::json();
        const auto a = readPpm(rest.substr(0, comma)), b = readPpm(rest.substr(comma + 1));
        if (!a || !b || a->w != b->w || a->h != b->h) return nlohmann::json();
        const Rect r = sceneRect(ctx, *a);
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
    return std::nullopt;
}

} // namespace ou::editor
