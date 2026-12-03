// The editor's rendering settings, view modes and render overlays (RenderSettings.hpp; docs/rendering.md).
#include "editor/RenderSettings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>

#include <imgui.h>

#include "collision/Collision.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

constexpr std::array<std::string_view, 9> kTriFlags{"--shadows", "--fxaa", "--hdr", "--shafts", "--snow-accumulation",
                                                    "--rt-lights", "--rt-reflections", "--rt-gi", "--shaders"};

std::optional<bool>* triField(config::GraphicsConfig& g, std::string_view f) {
    if (f == "--shadows") return &g.shadows;
    if (f == "--fxaa") return &g.fxaa;
    if (f == "--hdr") return &g.hdr;
    if (f == "--shafts") return &g.lightShafts;
    if (f == "--snow-accumulation") return &g.snowAccumulation;
    if (f == "--rt-lights") return &g.rtLights;
    if (f == "--rt-reflections") return &g.rtReflections;
    if (f == "--rt-gi") return &g.rtGi;
    if (f == "--shaders") return &g.originalShaders;
    return nullptr;
}

std::string number(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

// ABGR as the renderer's RGBA8 little-endian
constexpr uint32_t kSolid = 0xFF80E040u, kPassable = 0xFF909090u, kDynamic = 0xFF30A0FFu;

void line(std::vector<render::DebugLine>& out, glm::vec3 a, glm::vec3 b, uint32_t c) { out.push_back({{a.x, a.y, a.z}, {b.x, b.y, b.z}, c}); }

uint32_t markupColor(uint8_t type) { // a stable bright colour per markup type
    const uint32_t h = uint32_t(type) * 2654435761u;
    const auto ch = [&](int s) { return 96u + ((h >> s) & 0x9Fu); };
    return 0xFF000000u | ch(8) | ch(16) << 8 | ch(24) << 16;
}

} // namespace

const std::vector<std::string_view>& graphicsFlags() {
    static const std::vector<std::string_view> f{
        "--preset",     "--shaders",      "--msaa",          "--shadows",     "--fxaa",           "--hdr",        "--tonemap",
        "--rt",         "--rt-quality",   "--rt-lights",     "--rt-reflections", "--rt-gi",       "--ao",         "--ao-quality",
        "--water",      "--water-detail", "--water-color",   "--ocean",       "--atmosphere",     "--shafts",     "--weather",
        "--snow-accumulation", "--fx",    "--upscaler",      "--fsr-quality", "--sharpness",      "--frame-generation",
        "--anti-lag",   "--time-of-day",  "--day-length"};
    return f;
}

std::string graphicsFlagValue(const config::GraphicsConfig& g, std::string_view f) {
    if (f == "--shaders") return !g.originalShaders ? "default" : *g.originalShaders ? "original" : "generic";
    if (const auto* t = triField(const_cast<config::GraphicsConfig&>(g), f)) return !*t ? "default" : **t ? "on" : "off";
    if (f == "--preset") return g.preset;
    if (f == "--msaa") return std::to_string(g.msaa);
    if (f == "--tonemap") return g.tonemap;
    if (f == "--rt") return g.rt;
    if (f == "--rt-quality") return g.rtQuality;
    if (f == "--ao") return g.ao;
    if (f == "--ao-quality") return g.aoQuality;
    if (f == "--water") return g.water;
    if (f == "--water-detail") return g.waterDetail;
    if (f == "--water-color") return g.waterColor;
    if (f == "--ocean") return g.ocean;
    if (f == "--atmosphere") return g.atmosphere;
    if (f == "--weather") return g.weather;
    if (f == "--fx") return g.effects ? "on" : "off";
    if (f == "--upscaler") return g.upscaler;
    if (f == "--fsr-quality") return g.fsrQuality;
    if (f == "--sharpness") return number(g.sharpness);
    if (f == "--frame-generation") return g.frameGeneration ? "on" : "off";
    if (f == "--anti-lag") return g.antiLag ? "on" : "off";
    if (f == "--time-of-day") return g.timeOfDay;
    if (f == "--day-length") return number(g.dayLength);
    if (f == "--brightness") return number(g.brightness);
    return "";
}

std::string setGraphicsFlag(config::GraphicsConfig& g, std::string_view flag, std::string_view value) {
    if (auto* t = value == "default" ? triField(g, flag) : nullptr) { // an on / off override unset (--time-of-day's "default" is a value)
        t->reset();
        return "";
    }
    try {
        return config::applyGraphicsFlag(g, flag, value) ? "" : "unknown graphics flag " + std::string(flag);
    } catch (const std::exception& e) {
        return e.what();
    }
}

nlohmann::json graphicsJson(const config::GraphicsConfig& g) {
    auto j = nlohmann::json::object();
    for (const auto f : graphicsFlags()) j[std::string(f)] = graphicsFlagValue(g, f);
    return j;
}

config::GraphicsConfig currentGraphics(const EditorContext& ctx) { return *ctx.host->graphics; }

std::string applyGraphics(EditorContext& ctx, const config::GraphicsConfig& g, std::optional<std::string> renderer) {
    try {
        (void)config::resolve(g);
    } catch (const std::exception& e) {
        return e.what();
    }
    app::Display d = ctx.host->display();
    if (renderer && *renderer != ctx.host->rendererName) { // the same backend again would swap for nothing
        if (*renderer != "opengl" && *renderer != "vulkan") return "renderer must be opengl or vulkan";
        d.renderer = *renderer;
    }
    if (!ctx.host->setGraphics(g, d)) return "the engine refused the settings (see the log)";
    ctx.prefs.set("/rendering/graphics", graphicsJson(g));
    return "";
}

void applyBrightness(EditorContext& ctx, float b) {
    b = std::clamp(b, 0.5f, 2.0f);
    ctx.host->setBrightness(b);
    ctx.prefs.set("/rendering/brightness", b);
}

std::string rtUnavailable(const EditorContext& ctx) {
    const render::RtStatus s = ctx.host->renderer->rtStatus();
    if (s.supported) return "";
    if (ctx.host->rendererName != "vulkan") return "Ray tracing needs the Vulkan renderer.";
    return s.reason.empty() ? "This Vulkan device has no ray queries." : s.reason;
}

std::string fsrUnavailable(const EditorContext& ctx) {
    if (ctx.host->renderer->fsrSupported()) return "";
    if (ctx.host->rendererName != "vulkan") return "FSR needs the Vulkan renderer.";
    return ctx.host->renderer->upscalerSummary();
}

std::string antiLagUnavailable(const EditorContext& ctx) {
    if (ctx.host->renderer->antiLagSupported()) return "";
    return ctx.host->rendererName != "vulkan" ? "AMD Anti-Lag needs the Vulkan renderer." : "This Vulkan driver has no VK_AMD_anti_lag.";
}

void startRendering(EditorContext& ctx) {
    auto& r = ctx.render;
    r.startup = *ctx.host->graphics, r.startupBrightness = ctx.host->gfx->brightness, r.startupRenderer = ctx.host->rendererName;
    if (const auto j = ctx.prefs.get<nlohmann::json>("/rendering/graphics", nullptr); j.is_object()) {
        config::GraphicsConfig g = *r.startup;
        for (const auto& [flag, value] : j.items())
            if (value.is_string())
                if (const auto why = setGraphicsFlag(g, flag, value.get<std::string>()); !why.empty())
                    std::fprintf(stderr, "ou-editor: warning: preference %s %s: %s\n", flag.c_str(), value.get<std::string>().c_str(), why.c_str());
        if (const auto why = applyGraphics(ctx, g); !why.empty()) std::fprintf(stderr, "ou-editor: warning: preferred graphics not applied: %s\n", why.c_str());
    }
    if (const auto b = ctx.prefs.get<nlohmann::json>("/rendering/brightness", nullptr); b.is_number()) applyBrightness(ctx, b.get<float>());
    r.debugView = render::parseDebugView(ctx.prefs.get<std::string>("/viewport/viewMode", "lit")).value_or(render::DebugView::Lit);
    r.depthRange = std::clamp(ctx.prefs.get("/viewport/depthRange", r.depthRange), 100.0f, 200000.0f);
    r.showCollision = ctx.prefs.get("/viewport/showCollision", r.showCollision);
    r.showMarkup = ctx.prefs.get("/viewport/showMarkup", r.showMarkup);
    r.overlayRadius = std::clamp(ctx.prefs.get("/viewport/overlayRadius", r.overlayRadius), 500.0f, 50000.0f);
}

void saveViewPreferences(EditorContext& ctx) {
    const auto& r = ctx.render;
    ctx.prefs.set("/viewport/viewMode", render::debugViewName(r.debugView));
    ctx.prefs.set("/viewport/depthRange", r.depthRange);
    ctx.prefs.set("/viewport/showCollision", r.showCollision), ctx.prefs.set("/viewport/showMarkup", r.showMarkup);
    ctx.prefs.set("/viewport/overlayRadius", r.overlayRadius);
}

// ------------------------------------------------------------------------------------------------------------- viewport

std::string debugViewUnavailable(const EditorContext& ctx, render::DebugView v) {
    return ctx.host->renderer->supportsDebugView(v) ? "" : "The " + ctx.host->rendererName + " renderer does not draw this view.";
}

std::string debugViewLabel(render::DebugView v) {
    static constexpr std::array<const char*, render::kDebugViewCount> k{
        "Lit", "Albedo (unlit)", "Wireframe", "World Normals", "Depth", "Ambient Occlusion", "Lighting Only", "Shadow Cascades",
        "Material IDs", "Overdraw"};
    return k[size_t(v)];
}

namespace {
const char* debugViewTip(render::DebugView v) {
    using V = render::DebugView;
    switch (v) {
    case V::Lit: return "The normal frame.";
    case V::Albedo: return "Texture x vertex colour, no lighting.";
    case V::Wireframe: return "Triangle edges, coloured by material.";
    case V::WorldNormals: return "World-space normal x 0.5 + 0.5.";
    case V::Depth: return "View distance: black near, white at the depth range.";
    case V::AmbientOcclusion: return "The frame's AO term (CORTAO or RT AO); white without AO.";
    case V::LightingOnly: return "The generic shading's light (sun x shadow + ambient x AO) on white. TRU's translated materials mix their "
                                 "own light sets with the albedo in one program, so their per-material lighting cannot be shown apart.";
    case V::ShadowAtlas: return "The sun shadow map's 3 cascades (black without a map this frame).";
    case V::MaterialIds: return "A colour per material id (grey: none).";
    case V::Overdraw: return "Fragments per pixel: dark red 1, orange 8, white 32+.";
    }
    return "";
}
} // namespace

void setDebugView(EditorContext& ctx, render::DebugView v) {
    ctx.render.debugView = v;
    saveViewPreferences(ctx);
}

void renderFrame(EditorContext& ctx, render::FrameOptions& fo) {
    const auto v = ctx.render.debugView;
    fo.debugView = ctx.host->renderer->supportsDebugView(v) ? v : render::DebugView::Lit;
    fo.debugDepthRange = ctx.render.depthRange;
    environmentPreview(ctx, fo);
    waterFrame(ctx, fo);
}

void renderOverlayLines(EditorContext& ctx, std::vector<render::DebugLine>& out) {
    auto& r = ctx.render;
    r.collisionLines = r.markupLines = 0;
    lightShapeLines(ctx, out);
    waterShapeLines(ctx, out);
    if (!r.showCollision && !r.showMarkup) return;
    const glm::vec3 eye = ctx.viewCamera.position; // the lines are drawn outside Play only (EditorApp::selectionLines)
    const float r2 = r.overlayRadius * r.overlayRadius;
    const auto near = [&](glm::vec3 p) { const glm::vec3 d = p - eye; return glm::dot(d, d) <= r2; };
    const auto& col = ctx.host->world->collision();
    constexpr size_t kMaxLines = 300000; // shortcut: a hard cap instead of LOD; a larger radius just stops adding faces
    if (r.showCollision) {
        const size_t before = out.size();
        for (const auto& f : col.faces) {
            if (out.size() - before >= kMaxLines) break;
            const glm::vec3 a = col.vertices[f.v[0]], b = col.vertices[f.v[1]], c = col.vertices[f.v[2]];
            if (!near(a) && !near(b) && !near(c)) continue;
            const uint32_t k = (f.mask & collision::kSolidMask) ? kSolid : kPassable;
            line(out, a, b, k), line(out, b, c, k), line(out, c, a, k);
        }
        for (const auto& d : col.dynamics) {
            if (!d.shape || !near(glm::vec3(d.transform[3]))) continue;
            const auto& s = *d.shape;
            for (const auto& f : s.faces) {
                if (out.size() - before >= kMaxLines) break;
                glm::vec3 p[3];
                for (int i = 0; i < 3; ++i) p[i] = glm::vec3(d.transform * glm::vec4(s.vertices[f.v[i]], 1));
                line(out, p[0], p[1], kDynamic), line(out, p[1], p[2], kDynamic), line(out, p[2], p[0], kDynamic);
            }
        }
        r.collisionLines = out.size() - before;
    }
    if (r.showMarkup) {
        const size_t before = out.size();
        for (const auto& m : col.markup) {
            if (m.points.empty() || std::ranges::none_of(m.points, near)) continue;
            const uint32_t k = markupColor(m.type);
            for (size_t i = 1; i < m.points.size(); ++i) line(out, m.points[i - 1], m.points[i], k);
            const glm::vec3 p = m.points[0]; // a small cross marks the first point (a single-point markup is only that)
            for (int a = 0; a < 3; ++a) {
                glm::vec3 d(0);
                d[a] = 12;
                line(out, p - d, p + d, k);
            }
        }
        r.markupLines = out.size() - before;
    }
}

void viewModeButton(EditorContext& ctx, float right, float y) {
    auto& r = ctx.render;
    const std::string label = debugViewLabel(r.debugView);
    ImGui::SetCursorScreenPos({right - ImGui::CalcTextSize(label.c_str()).x - ImGui::GetStyle().FramePadding.x * 2, y});
    if (ImGui::Button((label + "##viewmode").c_str())) ImGui::OpenPopup("##viewmodes");
    ImGui::SetItemTooltip("View Mode (Alt+4 Lit, Alt+3 Albedo, Alt+2 Wireframe)");
    if (!ImGui::BeginPopup("##viewmodes")) return;
    for (int i = 0; i < render::kDebugViewCount; ++i)
        ctx.commands.menuItem("view.mode-" + std::string(render::debugViewName(render::DebugView(i))), ctx);
    ImGui::Separator();
    ImGui::SetNextItemWidth(180);
    if (ImGui::SliderFloat("Depth range", &r.depthRange, 100, 200000, "%.0f", ImGuiSliderFlags_Logarithmic)) saveViewPreferences(ctx);
    ImGui::SetItemTooltip("Depth view: the distance (world units) shown white.");
    ImGui::EndPopup();
}

void renderShowItems(EditorContext& ctx) {
    auto& r = ctx.render;
    bool changed = ImGui::Checkbox("Collision", &r.showCollision);
    ImGui::SetItemTooltip("Collision triangles near the camera: green solid, grey not solid (query mask), orange object shapes.");
    changed |= ImGui::Checkbox("Markup", &r.showMarkup);
    ImGui::SetItemTooltip("Traversal markup (ledges, ladders, poles, water, ...): its points, a colour per type.");
    ImGui::BeginDisabled(!r.showCollision && !r.showMarkup);
    ImGui::SetNextItemWidth(140);
    changed |= ImGui::SliderFloat("Radius", &r.overlayRadius, 500, 50000, "%.0f", ImGuiSliderFlags_Logarithmic);
    ImGui::SetItemTooltip("Collision and markup are drawn within this distance of the camera.");
    ImGui::EndDisabled();
    if (changed) saveViewPreferences(ctx);
}

void registerRenderCommands(CommandRegistry& reg) {
    for (int i = 0; i < render::kDebugViewCount; ++i) {
        const auto v = render::DebugView(i);
        const ImGuiKeyChord key = v == render::DebugView::Lit         ? ImGuiMod_Alt | ImGuiKey_4
                                  : v == render::DebugView::Albedo    ? ImGuiMod_Alt | ImGuiKey_3
                                  : v == render::DebugView::Wireframe ? ImGuiMod_Alt | ImGuiKey_2
                                                                      : ImGuiKey_None;
        Command c{"view.mode-" + std::string(render::debugViewName(v)), debugViewLabel(v), "View Mode", key, debugViewTip(v),
                  [v](EditorContext& x) { return debugViewUnavailable(x, v); }, [v](EditorContext& x) { setDebugView(x, v); },
                  [v](EditorContext& x) { return x.render.debugView == v; }};
        reg.add(std::move(c));
    }
    reg.add({"view.show-collision", "Show Collision", "View", ImGuiKey_None, "Collision triangles near the camera.", {},
             [](EditorContext& x) { x.render.showCollision = !x.render.showCollision, saveViewPreferences(x); },
             [](EditorContext& x) { return x.render.showCollision; }});
    reg.add({"view.show-markup", "Show Markup", "View", ImGuiKey_None, "Traversal markup points near the camera.", {},
             [](EditorContext& x) { x.render.showMarkup = !x.render.showMarkup, saveViewPreferences(x); },
             [](EditorContext& x) { return x.render.showMarkup; }});
}

} // namespace ou::editor
