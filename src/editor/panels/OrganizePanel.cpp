// Organize (docs/level-tools.md): copy / paste / replace, align / distribute / mirror / randomise, layers, tags,
// selection sets and the level sections (units and their portals). The body is Organize.cpp's.
#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/Organize.hpp"

namespace ou::editor {
namespace {

class OrganizePanel final : public Panel {
public:
    OrganizePanel() : Panel("Organize", Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        organizePanel(ctx);
        ImGui::End();
    }
};

} // namespace

std::unique_ptr<Panel> makeOrganizePanel() { return std::make_unique<OrganizePanel>(); }

} // namespace ou::editor
