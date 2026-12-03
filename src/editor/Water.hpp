// Water volume editing (docs/water.md): the loaded units' `watervolume` boxes as the world has them (game::findWater
// markup, type 10), their intro data's values and the project's water overrides (edit::Commands::setWater: the unit
// re-enters so findWater reads them), the viewport's volume shapes and the Enhanced water debug views.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "edit/Key.hpp"
#include "formats/Overrides.hpp"
#include "render/Renderer.hpp"

namespace ou::editor {

struct EditorContext;

struct WaterViewState {
    enum class Shapes : uint8_t { Off, Selected, All } shapes = Shapes::Off;
    int debug = 0; // render::kWaterDebugViews index; 0 = the game's own (F7)
    size_t shapeLines = 0; // the last frame's
};

struct WaterRow {
    edit::Key key;                        // the watervolume intro (unit, Kind::Intro, uid)
    size_t markup = 0;                    // its index in World::collision().markup
    glm::vec3 min{0}, max{0};             // world AABB; max.z = the surface now (scripts may move it)
    glm::vec3 centre{0}, half{0};         // box centre (world) and half extents (its frame)
    glm::vec2 axis{1, 0};                 // (cos yaw, sin yaw)
    bool waves = false, flow = false;     // live markup: sea waves / a current
    std::optional<formats::WaterValues> original; // the intro data's (nullopt: unreadable)
    std::optional<formats::WaterValues> values;   // the project's override values when it has one, else original
    bool overridden = false;
};

std::vector<WaterRow> loadedWater(EditorContext& ctx);
nlohmann::json waterJson(const formats::WaterValues& v); // the override document's spelling
// One water field ("depth", "halfExtents/2", "waves", "waveScale", "wave/1/3", "flowStrength", ...; "" with null
// resets the volume) as one undoable edit; the unit re-enters. "" = done, else why not.
std::string setWaterField(EditorContext& ctx, const WaterRow& row, std::string_view field, nlohmann::json value);

// Per frame: the volume shapes (box, surface plane, current) and the water debug view.
void waterShapeLines(EditorContext& ctx, std::vector<render::DebugLine>& out);
void waterFrame(EditorContext& ctx, render::FrameOptions& fo);
std::string waterDebugUnavailable(const EditorContext& ctx); // "" = Enhanced water draws the debug views

} // namespace ou::editor
