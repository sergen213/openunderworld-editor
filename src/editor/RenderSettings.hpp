// The editor's rendering settings (docs/rendering.md): the graphics the engine draws with, applied through the game's
// own apply path (app::HostContext::setGraphics / setBrightness / setTimeOfDayHours), and the viewport's view mode
// (render::FrameOptions::debugView) and render overlays (collision, markup). Both persist in the editor preferences
// (/rendering, /viewport), never in the game's --config file: the engine writes no graphics back while an editor is attached.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "config/Config.hpp"
#include "editor/Lighting.hpp"
#include "editor/Materials.hpp"
#include "editor/Physics.hpp"
#include "editor/Water.hpp"
#include "render/Renderer.hpp"

namespace ou::editor {

struct EditorContext;
class CommandRegistry;

struct RenderView {
    render::DebugView debugView = render::DebugView::Lit;
    float depthRange = 8000; // DebugView::Depth: world units black -> white
    bool showCollision = false, showMarkup = false;
    float overlayRadius = 4000; // collision / markup drawn within this distance of the camera
    size_t collisionLines = 0, markupLines = 0; // the last frame's

    // The launch's settings (Revert), the renderer it started on
    std::optional<config::GraphicsConfig> startup;
    float startupBrightness = 1;
    std::string startupRenderer;

    LightingState lighting;     // the Lighting / Environment panels (Lighting.hpp)
    WaterViewState water;       // the Water panel (Water.hpp)
    PhysicsViewState physics;   // the Physics panel, query tool and physics overlays (Physics.hpp)
    MaterialsState materials;   // the Materials panel (Materials.hpp)
    scene::Environment lookCopy; // environmentPreview's look for the frame
};

// ---- graphics (the flag spelling of config::applyGraphicsFlag: "--rt", "--ao", ...) ----
// Every graphics flag the panel edits, in the panel's order.
const std::vector<std::string_view>& graphicsFlags();
// The config's value of a flag as its command-line value ("default" for an unset on/off override).
std::string graphicsFlagValue(const config::GraphicsConfig& g, std::string_view flag);
// Sets a flag on `g` ("default" clears an on/off override). "" = set, else why not (unknown flag, bad value).
std::string setGraphicsFlag(config::GraphicsConfig& g, std::string_view flag, std::string_view value);
// The flags of `g` as a JSON object (the preferences' form).
nlohmann::json graphicsJson(const config::GraphicsConfig& g);

// The graphics applied now (host.graphics), a copy to edit.
config::GraphicsConfig currentGraphics(const EditorContext& ctx);
// `g` (and, when given, a renderer: "opengl" | "vulkan", a backend swap before the next frame) applied live through the
// game's apply path and stored in the preferences. "" = applied, else why not (config::resolve's reason; nothing changed).
std::string applyGraphics(EditorContext& ctx, const config::GraphicsConfig& g, std::optional<std::string> renderer = std::nullopt);
void applyBrightness(EditorContext& ctx, float brightness); // 0.5..2, live, preferences
// Why a setting cannot take effect on this renderer now ("" = it can).
std::string rtUnavailable(const EditorContext& ctx);  // ray tracing (RT shadows, reflections, GI, RT AO)
std::string fsrUnavailable(const EditorContext& ctx); // FSR upscaling and frame generation
std::string antiLagUnavailable(const EditorContext& ctx);

// Start (EditorHooks::start): the launch's settings kept, the preferences' graphics, brightness and view applied.
void startRendering(EditorContext& ctx);
void saveViewPreferences(EditorContext& ctx);

// ---- viewport ----
std::string debugViewUnavailable(const EditorContext& ctx, render::DebugView v); // "" = this renderer draws it
std::string debugViewLabel(render::DebugView v);                                  // "Wireframe", ...
void setDebugView(EditorContext& ctx, render::DebugView v);
// Per frame: the view mode into the frame; the collision / markup lines appended to `lines` (world frame).
void renderFrame(EditorContext& ctx, render::FrameOptions& fo);
void renderOverlayLines(EditorContext& ctx, std::vector<render::DebugLine>& lines);
// The viewport's "View Mode" button and menu (top right, left of Show); the Show menu's Collision / Markup items.
void viewModeButton(EditorContext& ctx, float right, float y); // `right`: its right edge (logical)
void renderShowItems(EditorContext& ctx);
// view.mode-<name>, view.show-collision, view.show-markup.
void registerRenderCommands(CommandRegistry& r);

// ---- editor test (EditorTest.hpp lists them) ----
std::optional<std::string> renderTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s);
std::optional<nlohmann::json> renderTestProbe(EditorContext& ctx, const std::string& name);

} // namespace ou::editor
