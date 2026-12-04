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

// The workspace's panels register themselves from their own .cpp (docs/ARCHITECTURE.md §5 "Adding a panel"):
//   OU_EDITOR_PANEL(LogPanel, 500);
// `order` places it in the Window menu (and the panel list): ascending, unique.
struct PanelRegistration {
    PanelRegistration(int order, std::unique_ptr<Panel> (*make)());
};
// Every registered panel, made fresh, by order.
std::vector<std::unique_ptr<Panel>> makePanels();

#define OU_EDITOR_PANEL(Class, order)                                                                                   \
    const ::ou::editor::PanelRegistration kRegister##Class {                                                            \
        order, []() -> std::unique_ptr<::ou::editor::Panel> { return std::make_unique<Class>(); }                       \
    }

} // namespace ou::editor
