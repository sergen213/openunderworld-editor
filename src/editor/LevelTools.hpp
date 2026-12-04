// Level and world editing tools (docs/level-tools.md): the placement palette (edit::PlacementCatalog: palette rows,
// click / drag placement onto the surface under the cursor) and trigger volume authoring (shapes as
// formats::UnitOverrides::triggers, box handles in the viewport, the Details section).
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>
#include <optional>
#include <string>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "edit/Arrange.hpp"
#include "edit/InstanceIndex.hpp"
#include "edit/Organization.hpp"
#include "edit/Placement.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/EditorContext.hpp"
#include "formats/Formats.hpp"

struct ImTextureData;

namespace ou::editor {

// (EditorContext.hpp holds LevelServices by pointer only)

struct LevelServices {
    edit::PlacementCatalog palette;
    std::optional<uint16_t> armed;    // the palette type a viewport click places (Esc / RMB disarm)
    std::optional<uint16_t> selected; // the palette's selected row (Replace with it: Organize)
    // Organize (Organize.cpp): the outliner's filter, the last copy (when the system clipboard has none), randomise
    // ranges, intro script base types by (unit, script id).
    edit::Filter filter;
    std::string clipboard;
    edit::RandomRanges random;
    uint32_t seed = 1;
    std::map<std::pair<std::string, uint32_t>, std::string> scriptBases;
    // Levels (Levels.cpp): the measurement tool's points (world), bounds display, a preview capture in progress and the
    // Levels panel's selected unit with its preview texture.
    bool measuring = false, showBounds = false;
    std::vector<glm::vec3> measurePoints;
    size_t boundsLines = 0; // bounds edges drawn last frame (tests)
    struct PreviewJob {
        std::string unit;
        int stage = 0, frames = 0; // 0 settling, 1 waiting for the screenshot file
        EditorCamera camera;       // restored afterwards, with the selection
        std::vector<edit::Key> selection;
        std::array<float, 4> crop{}; // the viewport in framebuffer pixels at the capture
        EditorContext::ViewportSettings view; // restored afterwards (overlays off while capturing)
        render::DebugView debugView = render::DebugView::Lit; // restored (the capture draws albedo: no fog, no darkness)
    };
    std::optional<PreviewJob> preview;
    std::string selectedLevel, previewUnit; // previewUnit: what previewTexture holds
    std::shared_ptr<ImTextureData> previewTexture;
    // A trigger handle drag: the shape at its start and now (drawn as it goes, one edit at release).
    struct HandleDrag {
        edit::Key key;
        int handle = 0; // axis * 2 + (negative side); spheres: 0 = the radius
        formats::TriggerShape start, now;
        glm::vec2 from{0}, dir{1, 0};
        float pixelsPerUnit = 1;
    };
    std::optional<HandleDrag> drag;
    size_t handleLines = 0; // handles drawn last frame (tests)
};
LevelServices& level(EditorContext& ctx, bool scan = false); // made on first use; `scan`: the palette is needed (its scan starts)

// A trigger volume / plane intro of a loaded unit as the editor edits it.
struct TriggerRow {
    edit::Key key;
    bool plane = false;
    std::optional<formats::TriggerShape> original; // the intro data's (none: an editor volume without data)
    formats::TriggerShape shape;                   // what applies: the project's values, else the data's
    bool overridden = false;
    glm::mat4 world{1}; // the intro's world matrix (T R, no scale)
};
std::optional<TriggerRow> triggerRow(EditorContext& ctx, const edit::Key& key);
nlohmann::json shapeJson(const formats::TriggerShape& s);
// The whole shape as one undoable edit (the unit re-enters); nullopt `s` resets to the data's. "" = done.
std::string setTriggerShape(EditorContext& ctx, const TriggerRow& row, std::optional<formats::TriggerShape> s);

// Places a palette type at `world` (the current unit; grid snap when on) facing `yaw` and selects it. "" = placed.
std::string placeObject(EditorContext& ctx, uint16_t objectId, glm::vec3 world, float yaw = 0);
// The point a placement at a logical viewport point lands on: the surface under it, else 1000 units ahead.
std::optional<glm::vec3> placementPoint(EditorContext& ctx, glm::vec2 logical);

// Viewport input before selection (ViewportPanel): palette drops and armed clicks, trigger handles. True: it took the
// mouse this frame (no click selection).
bool viewportLevelInput(EditorContext& ctx, glm::vec2 at, glm::vec2 size);
// The Details panel's Trigger shape section (nothing for an intro that is not a trigger volume / plane).
void triggerDetails(EditorContext& ctx, const edit::Instance& in, const std::string& blocked);

// Editor-test steps and probes (EditorTest.hpp lists them).
std::optional<std::string> levelTestStep(EditorContext& ctx, const std::string& d, const nlohmann::json& s);
std::optional<nlohmann::json> levelTestProbe(EditorContext& ctx, const std::string& n);

} // namespace ou::editor
