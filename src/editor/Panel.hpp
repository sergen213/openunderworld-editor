// A dockable editor panel (docs/ARCHITECTURE.md §5): one class per panel (src/editor/panels/), drawn every frame it is
// visible. Its id is its Dear ImGui window name (the docked layout in imgui.ini and the "panels/<id>" preference use it).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ou::editor {

struct EditorContext;

class Panel {
public:
    // Where the default layout docks it.
    enum class Slot : uint8_t { Centre, Right, RightBottom, Bottom, Floating }; // Floating: a window of its own, closed by default

    Panel(std::string id, Slot slot, bool closable = true) : id_(std::move(id)), slot_(slot), closable_(closable) {}
    virtual ~Panel() = default;

    const std::string& id() const { return id_; }
    Slot slot() const { return slot_; }
    bool closable() const { return closable_; } // closable panels get a Window menu toggle ("window.<id>")
    bool visible = true;

    // Begin(id(), closable ? &visible : nullptr) ... End(); called only while visible.
    virtual void draw(EditorContext& ctx) = 0;

private:
    std::string id_;
    Slot slot_;
    bool closable_;
};

// The workspace's panels, in Window menu order (panels/*.cpp).
std::unique_ptr<Panel> makeViewportPanel();
std::unique_ptr<Panel> makeOutlinerPanel();
std::unique_ptr<Panel> makeDetailsPanel();
std::unique_ptr<Panel> makeContentBrowserPanel();
std::unique_ptr<Panel> makeLogPanel();
std::unique_ptr<Panel> makeWorldSettingsPanel();
std::unique_ptr<Panel> makeHistoryPanel();
std::unique_ptr<Panel> makeAssetInspectorPanel();
std::unique_ptr<Panel> makeImportExportPanel();
// Runtime inspection (docs/runtime-panels.md)
std::unique_ptr<Panel> makePlayerPanel();
std::unique_ptr<Panel> makeCameraPanel();
std::unique_ptr<Panel> makeTriggersPanel();
std::unique_ptr<Panel> makeEnemiesPanel();
std::unique_ptr<Panel> makeRuntimeStatsPanel();
// Debugging and profiling (docs/debugging.md)
std::unique_ptr<Panel> makeConsolePanel();
std::unique_ptr<Panel> makeProfilerPanel();
std::unique_ptr<Panel> makeValidationPanel();
std::unique_ptr<Panel> makeRenderingPanel();
std::unique_ptr<Panel> makeLightingPanel();
std::unique_ptr<Panel> makeEnvironmentPanel();
std::unique_ptr<Panel> makeWaterPanel();
std::unique_ptr<Panel> makeMaterialsPanel();
std::unique_ptr<Panel> makeInteractionPanel(); // gameplay (InteractionPanel.cpp)
std::unique_ptr<Panel> makeEventGraphPanel();  // gameplay (EventGraphPanel.cpp)
std::unique_ptr<Panel> makeAnimationPanel();   // animation (AnimationPanel.cpp)
std::unique_ptr<Panel> makeAudioPanel();       // sounds, emitters, play log (AudioPanel.cpp)
std::unique_ptr<Panel> makeEffectsPanel();     // object effects + preview (EffectsPanel.cpp)
std::unique_ptr<Panel> makePhysicsPanel();
// Level tools (docs/level-tools.md)
std::unique_ptr<Panel> makePlacementPanel();
std::unique_ptr<Panel> makeOrganizePanel();
std::unique_ptr<Panel> makeLevelsPanel();

} // namespace ou::editor
