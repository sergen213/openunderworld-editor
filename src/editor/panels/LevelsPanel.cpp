// Levels (docs/level-tools.md "Levels"): the install's units with metadata, previews, notes, variants, export / import,
// and the Measure / Bounds toggles. The body is Levels.cpp's.
#include <algorithm>

#include <imgui.h>

#include "editor/EditorContext.hpp"
#include "editor/LevelTools.hpp"
#include "editor/Levels.hpp"

namespace ou::editor {
namespace {

class LevelsPanel final : public Panel {
public:
    LevelsPanel() : Panel("Levels", Slot::Floating) {}

    void draw(EditorContext& ctx) override {
        if (level(ctx).preview) return; // not over the viewport while it is captured
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowSize(ImVec2(std::min(1000.0f, vp->WorkSize.x * 0.9f), std::min(680.0f, vp->WorkSize.y * 0.9f)), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        levelsPanel(ctx);
        ImGui::End();
    }
};

} // namespace

std::unique_ptr<Panel> makeLevelsPanel() { return std::make_unique<LevelsPanel>(); }

} // namespace ou::editor
