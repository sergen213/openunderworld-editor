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
    enum class Slot : uint8_t { Centre, Right, RightBottom, Bottom };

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
std::unique_ptr<Panel> makeInteractionPanel(); // gameplay (InteractionPanel.cpp)
std::unique_ptr<Panel> makeEventGraphPanel();  // gameplay (EventGraphPanel.cpp)
std::unique_ptr<Panel> makeAnimationPanel();   // animation (AnimationPanel.cpp)
std::unique_ptr<Panel> makeAudioPanel();       // sounds, emitters, play log (AudioPanel.cpp)
std::unique_ptr<Panel> makeEffectsPanel();     // object effects + preview (EffectsPanel.cpp)

} // namespace ou::editor
