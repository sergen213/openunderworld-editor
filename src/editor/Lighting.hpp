// Lighting and environment editing (docs/lighting.md): the loaded units' lights and environments as the project has
// them, edits through edit::Commands (the unit override document: "lights", "environment"), an editor-only preview
// layer (disabled / solo lights: published with the overrides, never saved) and the viewport's light shapes.
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "edit/Key.hpp"
#include "formats/Formats.hpp"
#include "formats/Overrides.hpp"
#include "render/Renderer.hpp"

namespace ou::editor {

struct EditorContext;

struct LightingState {
    std::set<edit::Key> disabled;    // preview: these lights off
    std::optional<edit::Key> solo;   // preview: every other loaded light off
    enum class Shapes : uint8_t { Off, Selected, All } shapes = Shapes::Selected;
    size_t shapeLines = 0; // the last frame's
    // Environment panel drag preview: these values shown for `previewUnit` (FrameOptions::unitLook) until released
    std::optional<formats::EnvironmentValues> preview;
    std::string previewUnit;
    std::optional<formats::EnvironmentValues> lastLook; // the last frame's unit look (FrameOptions::unitLook), for tests
    // effective units (project overrides applied), per History revision
    std::map<std::string, std::shared_ptr<const formats::Unit>> units;
    uint64_t unitsRevision = ~0ull;
    bool unitsProject = false;
};

struct LightRow {
    edit::Key key;
    scene::Light light; // as the project has it (unit frame)
    glm::vec3 world{0}; // its position in the world
};

// The unit as the open project has it (the game data's own without one); null when unknown.
const formats::Unit* effectiveUnit(EditorContext& ctx, const std::string& unit);
// Every light of the loaded units, in unit then index order.
std::vector<LightRow> loadedLights(EditorContext& ctx);
bool lightOff(const EditorContext& ctx, const edit::Key& k); // the preview turns it off
// The values as the override document spells them (formats::overridesToJson).
nlohmann::json environmentJson(const formats::EnvironmentValues& v);

// A light's override field ("radius", "color", "lit", "coneInner", "fadeRange", ...: formats::LightValues JSON) and the
// unit's environment field ("fogFar", "sunColor", "pssmSplits/0", ...; "" with null resets it) set as one undoable
// edit. "" = done, else why not (no project, Play running, locked, refused).
std::string setLightField(EditorContext& ctx, const edit::Key& k, std::string_view field, nlohmann::json value);
std::string setEnvironmentField(EditorContext& ctx, const std::string& unit, std::string_view field, nlohmann::json value);

// The preview layer (editor-only): published over the project's overrides, re-decoded at once.
void setLightOff(EditorContext& ctx, const edit::Key& k, bool off);
void setSoloLight(EditorContext& ctx, std::optional<edit::Key> k);
void clearLightPreview(EditorContext& ctx);
void lightPreviewLayer(EditorContext& ctx, std::map<std::string, formats::UnitOverrides>& set); // edit::Commands::Hooks::preview

// Per frame: the light shapes (range spheres, spot cones, direction arrows in the light's colour) and the environment
// drag preview.
void lightShapeLines(EditorContext& ctx, std::vector<render::DebugLine>& out);
void environmentPreview(EditorContext& ctx, render::FrameOptions& fo);

} // namespace ou::editor
