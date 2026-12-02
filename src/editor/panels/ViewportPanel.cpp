// Viewport: the 3D scene's rectangle (FrameOptions::sceneRect; the scene, drawn before the UI, shows through this
// transparent window), the camera controls' hover area and the toasts.
#include <algorithm>
#include <cmath>

#include <imgui.h>

#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

class ViewportPanel final : public Panel {
public:
    ViewportPanel() : Panel("Viewport", Slot::Centre, false) {}

    void draw(EditorContext& ctx) override {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::SetNextWindowBgAlpha(0);
        ImGui::Begin(id().c_str(), nullptr, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        const ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
        ctx.viewportRect = {at.x, at.y, size.x, size.y};
        ImGui::InvisibleButton("##scene", {std::max(1.0f, size.x), std::max(1.0f, size.y)},
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        ctx.viewportHovered = ImGui::IsItemHovered();
        // The scene's rectangle in window pixels. A new size rebuilds the renderer's targets (a GPU wait): not while a
        // splitter or window is being dragged, only once the mouse is released.
        const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
        const render::ScreenRect want{int(std::lround(at.x * scale.x)), int(std::lround(at.y * scale.y)),
                                      std::max(1, int(std::lround(size.x * scale.x))), std::max(1, int(std::lround(size.y * scale.y)))};
        const bool dragging = ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ctx.viewportHovered;
        auto& r = ctx.sceneRect;
        if (!r || (!dragging && (r->x != want.x || r->y != want.y || r->width != want.width || r->height != want.height))) r = want;
        // what the viewport is doing, top-left
        ImGui::SetCursorScreenPos({at.x + 8, at.y + 6});
        if (ctx.mode == Mode::Play)
            ImGui::TextColored({1, 1, 1, 0.85f}, ctx.gameInput ? "PLAY - Shift+F1 releases the mouse, Esc stops" : "PLAY - click to control Lara, Esc stops");
        else
            ImGui::TextColored({1, 1, 1, 0.85f}, "%s - RMB+WASD/QE fly, wheel: speed %.0f | MMB pan | Alt+LMB orbit",
                               ctx.mode == Mode::Edit ? "Perspective" : "SIMULATE", ctx.camera.speed);
        ImGui::End();
        ctx.notify.draw(at.x, at.y, size.x, size.y);
    }
};

} // namespace

std::unique_ptr<Panel> makeViewportPanel() { return std::make_unique<ViewportPanel>(); }

} // namespace ou::editor
