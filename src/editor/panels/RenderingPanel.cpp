// Rendering: the graphics the engine draws with, edited live through the game's own apply path (RenderSettings.hpp).
// Rows a renderer cannot honour are greyed with the reason as their tooltip.
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <utility>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/RenderSettings.hpp"

namespace ou::editor {
namespace {

using Item = std::pair<const char*, const char*>; // config value, label

constexpr const char* kRt[]{"off", "sun shadows", "full"};
constexpr const char* kAo[]{"off", "CORTAO", "ray traced"};
constexpr const char* kAtmosphere[]{"off", "low", "medium", "high"};
constexpr const char* kWeather[]{"off", "the unit's", "rain", "snow"};

class RenderingPanel final : public Panel {
public:
    RenderingPanel() : Panel("Rendering", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        auto& h = *ctx.host;
        g_ = currentGraphics(ctx);
        try {
            rs_ = config::resolve(g_);
        } catch (const std::exception&) {
        }
        changed_ = false;
        status(ctx);

        if (section("Renderer")) {
            const std::string switching = h.display().renderer != h.rendererName && h.display().renderer != "auto" ? "Switching..." : "";
            rowLabel("Renderer", switching);
            int cur = h.rendererName == "vulkan" ? 0 : 1;
            const char* names[]{"Vulkan", "OpenGL"};
            ImGui::BeginDisabled(!switching.empty());
            if (ImGui::Combo("##renderer", &cur, names, 2)) report(ctx, applyGraphics(ctx, g_, cur == 0 ? "vulkan" : "opengl"));
            ImGui::EndDisabled();
            tip("The backend; a change swaps it before the next frame (the editor UI follows).");
            combo("Preset", "--preset", {{"enhanced", "Enhanced"}, {"original", "Original"}}, "",
                  "Original: tru.exe's look (its own shaders, PSSM sun shadows, no RT / AO / atmosphere). Enhanced: ours on top.");
            combo("Shaders", "--shaders", {{"default", "Default (original)"}, {"original", "Original (TRU's translated)"}, {"generic", "Generic"}}, "",
                  "TRU's translated D3D9 shaders, or the engine's generic shading for every material.");
            endSection();
        }
        if (section("Image")) {
            const std::string fsr = rs_.fsr ? "FSR renders without MSAA and FXAA (its own temporal anti-aliasing)." : "";
            combo("MSAA", "--msaa", {{"0", def(std::to_string(rs_.msaa) + "x")}, {"1", "Off"}, {"2", "2x"}, {"4", "4x"}, {"8", "8x"}}, fsr,
                  "Multisample anti-aliasing.");
            tri("FXAA", "--fxaa", rs_.fxaa, fsr, "Fast approximate anti-aliasing in the post pass.");
            tri("Shadows", "--shadows", rs_.shadows || rs_.pssm, "",
                "The sun's shadow map (generic shading), or tru.exe's PSSM cascades with the Original preset.");
            tri("HDR", "--hdr", rs_.hdr, "", "HDR scene buffer with the ACES fit in the post pass.");
            combo("Tone map", "--tonemap", {{"original", "Original"}, {"agx", "AgX"}}, "",
                  "Original: the scene as drawn. AgX: Oklab gamut compression and an AgX-style display curve.");
            rowLabel("Brightness");
            float b = h.gfx->brightness;
            if (ImGui::SliderFloat("##brightness", &b, 0.5f, 2.0f, "%.2f")) applyBrightness(ctx, b);
            tip("Post-pass gamma: out = in^(1 / brightness); 1 is neutral.");
            check("Effects", "--fx", g_.effects, "", "The original particle effects, ribbons, lightning, glows, effect lights and screen filters.");
            endSection();
        }
        if (section("Ray tracing")) {
            const std::string rt = rtUnavailable(ctx);
            const std::string preset = g_.preset == "original" ? "Explicit ray tracing needs the Enhanced preset." : "";
            combo("Mode", "--rt", {{"auto", def(kRt[std::min(rs_.rt, 2)])}, {"off", "Off"}, {"shadows", "Sun shadows"}, {"full", "Full"}}, rt,
                  "Hardware ray queries: sun shadows; Full adds local-light shadows, water reflections and one-bounce sun GI.",
                  [&](std::string_view v) { return v == "shadows" || v == "full" ? preset : std::string(); });
            const std::string off = !rt.empty() ? rt : rs_.rt == 0 ? "Ray tracing is off." : "";
            combo("Shadow rays", "--rt-quality", {{"low", "Low (1 per pixel)"}, {"medium", "Medium (2)"}, {"high", "High (4)"}}, off, "Shadow rays per pixel.");
            tri("Local lights", "--rt-lights", rs_.rtLights, off, "Ray-traced shadows of point / spot shadow lights (flashlight, fixtures).");
            tri("Reflections", "--rt-reflections", rs_.rtReflections, off, "Ray-traced water reflections (replace screen-space ones).");
            tri("Sun GI", "--rt-gi", rs_.rtGi, off, "One-bounce ray-traced sun light.");
            endSection();
        }
        if (section("Ambient occlusion")) {
            const std::string rt = rtUnavailable(ctx);
            combo("Mode", "--ao", {{"auto", def(kAo[std::min(rs_.ao, 2)])}, {"off", "Off"}, {"cortao", "CORTAO"}, {"rt", "Ray traced"}}, "",
                  "CORTAO: screen-space ray-traced AO (both renderers). Ray traced: hardware rays (Vulkan RT).",
                  [&](std::string_view v) { return v == "rt" ? rt : std::string(); });
            combo("CORTAO samples", "--ao-quality", {{"low", "8"}, {"medium", "12"}, {"high", "16"}, {"ultra", "32"}},
                  rs_.ao == 0 ? "Ambient occlusion is off." : "", "CORTAO's sample count per pixel.");
            endSection();
        }
        if (section("Water")) {
            combo("Water", "--water", {{"auto", def(rs_.water ? "enhanced" : "original")}, {"original", "Original"}, {"enhanced", "Enhanced"}}, "",
                  "Original: TRU's own water shaders. Enhanced: waves, refraction, absorption, foam, reflections, ripples, caustics.");
            const std::string enh = rs_.water != 1 ? "Enhanced water only." : "";
            combo("Detail", "--water-detail", {{"auto", def(rs_.waterDetail ? "high" : "standard")}, {"standard", "Standard"}, {"high", "High"}}, enh,
                  "High: swell, flow, glitter, thickness-tested and lamp reflections, geometry swell.");
            combo("Colour", "--water-color",
                  {{"auto", "Auto (per chapter)"}, {"original", "Original (the unit's)"}, {"emerald", "Emerald"}, {"coral_lagoon", "Coral lagoon"},
                    {"pelagic_cobalt", "Pelagic cobalt"}, {"mineral_jade", "Mineral jade"}, {"subpolar_slate", "Subpolar slate"}, {"clear", "Clear (pool)"}},
                  enh, "The Enhanced water's palette.");
            combo("Open sea", "--ocean", {{"fft", "FFT ocean"}, {"procedural", "Procedural (afl_ext)"}}, enh, "Enhanced water's open seas.");
            endSection();
        }
        if (section("Atmosphere and weather")) {
            combo("Atmosphere", "--atmosphere",
                  {{"auto", def(kAtmosphere[std::clamp(rs_.atmosphere, 0, 3)])}, {"off", "Off"}, {"low", "Low (height fog)"}, {"medium", "Medium (+ sun shafts)"},
                    {"high", "High (48 taps)"}},
                  "", "Height fog and sun shafts.");
            tri("Sun shafts", "--shafts", rs_.lightShafts, rs_.atmosphere < 2 ? "Sun shafts need atmosphere Medium or High." : "", "");
            combo("Weather", "--weather", {{"auto", def(kWeather[std::clamp(rs_.weather, 0, 3)])}, {"off", "Off"}, {"rain", "Rain"}, {"snow", "Snow"}}, "",
                  "Enhanced weather: the unit's own rain / snow, forced rain or snow, or none.");
            tri("Snow build-up", "--snow-accumulation", rs_.snowAccumulation, rs_.weather == 0 ? "Weather is off." : "",
                "Snow builds up on surfaces and on Lara.");
            endSection();
        }
        if (section("Upscaling")) {
            const std::string fsr = fsrUnavailable(ctx);
            combo("Upscaler", "--upscaler", {{"off", "Off"}, {"fsr", "AMD FSR"}}, fsr, "Temporal upscaling from a lower render resolution.");
            const std::string off = !fsr.empty() ? fsr : !rs_.fsr ? "FSR is off." : "";
            combo("FSR quality", "--fsr-quality",
                  {{"native", "Native (AA only)"}, {"quality", "Quality (1.5x)"}, {"balanced", "Balanced (1.7x)"}, {"performance", "Performance (2x)"},
                    {"ultra_performance", "Ultra performance (3x)"}},
                  off, "Render resolution divisor.");
            rowLabel("Sharpness", off);
            float sh = g_.sharpness;
            ImGui::BeginDisabled(!off.empty());
            ImGui::SliderFloat("##sharpness", &sh, 0, 1, "%.2f");
            if (ImGui::IsItemDeactivatedAfterEdit()) set("--sharpness", std::to_string(sh));
            ImGui::EndDisabled();
            tip(off.empty() ? "FSR sharpening (0 = off)." : off.c_str());
            check("Frame generation", "--frame-generation", g_.frameGeneration, off, "One generated frame between real ones.");
            check("Anti-Lag", "--anti-lag", g_.antiLag, antiLagUnavailable(ctx), "AMD Anti-Lag (VK_AMD_anti_lag).");
            endSection();
        }
        if (section("Time of day")) {
            combo("Mode", "--time-of-day", {{"default", "Default (the unit's own)"}, {"day", "Day (12:00)"}, {"night", "Night (21:00)"}, {"cycle", "Cycle"}}, "",
                  "Outdoor units: the sun's daily arc, moon and stars at night. Indoor units (Croft Manor, caves, tombs) keep their lighting.");
            const bool cycle = rs_.timeOfDay == 3;
            rowLabel("Day length", cycle ? "" : "Day length is the cycle's.");
            float len = g_.dayLength;
            ImGui::BeginDisabled(!cycle);
            ImGui::SliderFloat("##daylength", &len, 1, 240, "%.0f min", ImGuiSliderFlags_Logarithmic);
            if (ImGui::IsItemDeactivatedAfterEdit()) set("--day-length", std::to_string(len));
            ImGui::EndDisabled();
            tip("Real minutes per in-game day (the cycle runs on game time: it stands still in Edit mode).");
            const double hours = h.timeOfDayHours();
            const std::string clockWhy = !cycle ? (rs_.timeOfDay == 0 ? "Default: the unit's own lighting." : "Day and Night are fixed hours.")
                                         : hours < 0 ? "This unit keeps its own lighting (indoor)." : "";
            rowLabel("Clock", clockWhy);
            float hh = hours < 0 ? 0.0f : float(hours);
            char label[16];
            std::snprintf(label, sizeof label, "%02d:%02d", int(hh) % 24, int(std::fmod(hh, 1.0f) * 60));
            ImGui::BeginDisabled(!clockWhy.empty());
            if (ImGui::SliderFloat("##clock", &hh, 0, 24, label)) h.setTimeOfDayHours(hh);
            ImGui::EndDisabled();
            tip(clockWhy.empty() ? "The cycle's hour now." : clockWhy.c_str());
            endSection();
        }
        ImGui::Separator();
        const bool startup = ctx.render.startup.has_value();
        ImGui::BeginDisabled(!startup);
        if (ImGui::Button("Revert to launch settings")) {
            report(ctx, applyGraphics(ctx, *ctx.render.startup, ctx.render.startupRenderer));
            applyBrightness(ctx, ctx.render.startupBrightness);
        }
        ImGui::EndDisabled();
        tip(!startup ? "No launch settings recorded."
                     : "The graphics this run started with (its --config / flags). The editor keeps its settings in its preferences, never in --config.");
        if (changed_) report(ctx, applyGraphics(ctx, g_));
        ImGui::End();
    }

private:
    // "Default (<what the preset resolves to>)"; one per combo call (the buffer is reused).
    const char* def(const std::string& what) {
        defLabel_ = "Default (" + what + ")";
        return defLabel_.c_str();
    }
    static void tip(const char* t) {
        if (t && *t) ImGui::SetItemTooltip("%s", t);
    }
    static void report(EditorContext& ctx, const std::string& why) {
        if (!why.empty()) ctx.notify.error("Graphics not applied: " + why);
    }
    bool section(const char* name) {
        if (!ImGui::CollapsingHeader(name, ImGuiTreeNodeFlags_DefaultOpen)) return false;
        if (!ImGui::BeginTable(name, 2, ImGuiTableFlags_SizingStretchProp)) return false;
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, 120);
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }
    static void endSection() { ImGui::EndTable(); }
    // The row's label (greyed with `why` as its tooltip), then the value cell, full width.
    static void rowLabel(const char* label, const std::string& why = "") {
        ImGui::TableNextRow(), ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        if (why.empty()) ImGui::TextUnformatted(label);
        else ImGui::TextDisabled("%s", label), ImGui::SetItemTooltip("%s", why.c_str());
        ImGui::TableNextColumn(), ImGui::SetNextItemWidth(-FLT_MIN);
    }
    void set(std::string_view flag, const std::string& value) {
        if (setGraphicsFlag(g_, flag, value).empty()) changed_ = true;
    }
    // A choice over config values; `why` greys the row, itemWhy(value) one choice.
    void combo(const char* label, const char* flag, std::initializer_list<Item> items, const std::string& why, const char* help,
               std::function<std::string(std::string_view)> itemWhy = {}) {
        rowLabel(label, why);
        const std::string cur = graphicsFlagValue(g_, flag);
        const char* shown = cur.c_str();
        for (const auto& [v, l] : items)
            if (cur == v) shown = l;
        ImGui::BeginDisabled(!why.empty());
        if (ImGui::BeginCombo((std::string("##") + flag).c_str(), shown)) {
            for (const auto& [v, l] : items) {
                const std::string no = itemWhy ? itemWhy(v) : "";
                if (ImGui::Selectable(l, cur == v, no.empty() ? 0 : ImGuiSelectableFlags_Disabled)) set(flag, v);
                if (!no.empty()) ImGui::SetItemTooltip("%s", no.c_str());
            }
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        tip(!why.empty() ? why.c_str() : help);
    }
    // An on / off override with the preset's default (shown resolved).
    void tri(const char* label, const char* flag, bool resolved, const std::string& why, const char* help) {
        char d[32];
        std::snprintf(d, sizeof d, "Default (%s)", resolved ? "on" : "off");
        combo(label, flag, {{"default", d}, {"on", "On"}, {"off", "Off"}}, why, help);
    }
    void check(const char* label, const char* flag, bool value, const std::string& why, const char* help) {
        rowLabel(label, why);
        ImGui::BeginDisabled(!why.empty());
        if (ImGui::Checkbox((std::string("##") + flag).c_str(), &value)) set(flag, value ? "on" : "off");
        ImGui::EndDisabled();
        tip(!why.empty() ? why.c_str() : help);
    }
    void status(EditorContext& ctx) {
        auto& h = *ctx.host;
        const render::RtStatus rt = h.renderer->rtStatus();
        ImGui::Text("%s renderer", h.rendererName == "vulkan" ? "Vulkan" : "OpenGL");
        ImGui::TextWrapped("%s", render::rtSummary(rt, render::RayTracing(rs_.rt), rs_.rtRays).c_str());
        ImGui::Text("AO drawn: %s", kAo[std::min<size_t>(size_t(rt.ao), 2)]);
        ImGui::TextWrapped("%s", h.renderer->upscalerSummary().c_str());
    }

    config::GraphicsConfig g_;
    config::GraphicsSettings rs_;
    bool changed_ = false;
    std::string defLabel_;
};

} // namespace

OU_EDITOR_PANEL(RenderingPanel, 1800);

} // namespace ou::editor
