// Viewport: the 3D scene's rectangle (FrameOptions::sceneRect; the scene, drawn before the UI, shows through this
// transparent window), the camera controls' hover area, click / box selection, the transform gizmo (ImGuizmo), the
// Show menu and the toasts.
#include <algorithm>
#include <cmath>

#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>
#include <ImGuizmo.h>

#include "editor/EditorContext.hpp"
#include "editor/LevelTools.hpp"
#include "editor/Widgets.hpp"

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
        const bool editing = ctx.mode != Mode::Play;
        const bool gizmo = editing && gizmoDraw(ctx, at, size); // before the scene button: it must not hide the gizmo's hover
        ImGui::SetNextItemAllowOverlap(); // the Show button sits on it
        if (!gizmo)
            ImGui::InvisibleButton("##scene", {std::max(1.0f, size.x), std::max(1.0f, size.y)},
                                   ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        else
            ImGui::Dummy({std::max(1.0f, size.x), std::max(1.0f, size.y)});
        const ImVec2 mouse = ImGui::GetMousePos();
        const bool inside = mouse.x >= at.x && mouse.y >= at.y && mouse.x < at.x + size.x && mouse.y < at.y + size.y;
        ctx.viewportHovered = ImGui::IsWindowHovered() && inside;
        const bool levelInput = editing && viewportLevelInput(ctx, {at.x, at.y}, {size.x, size.y}); // palette drops / clicks, trigger handles
        if (editing && !gizmo && !levelInput) selectInput(ctx, at);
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
            ImGui::TextColored({1, 1, 1, 0.85f}, "%s - LMB select / box | RMB+WASD/QE fly, wheel: speed %.0f | MMB pan | Alt+LMB orbit",
                               ctx.mode == Mode::Edit ? "Perspective" : "SIMULATE", ctx.camera.speed);
        if (editing && !ctx.selection.keys().empty() && ctx.view.tool != EditorContext::Tool::Select)
            if (const auto why = ctx.editBlocked(); !why.empty()) // why the selection shows no gizmo
                ImGui::SetCursorScreenPos({at.x + 8, at.y + 26}), ImGui::TextColored({1, 0.8f, 0.4f, 0.9f}, "Read only: %s", why.c_str());
        if (ctx.mode != Mode::Edit) // the runtime, not the authored level: a border in the session's colour
            ImGui::GetWindowDrawList()->AddRect(at, ImVec2(at.x + size.x, at.y + size.y),
                                                ImGui::GetColorU32(modeColour(false, ctx.mode == Mode::Play, ctx.paused)), 0.0f, 4.0f);
        showMenu(ctx, at, size);
        viewModeButton(ctx, at.x + size.x - 76, at.y + 4); // right-aligned, left of Show
        ImGui::End();
        ctx.notify.draw(at.x, at.y, size.x, size.y);
    }

private:
    // The gizmo for the selection (Move / Rotate / Scale tool, edits allowed). True while the mouse is over it or it is
    // being dragged: then it, not selection, has the mouse.
    bool gizmoDraw(EditorContext& ctx, ImVec2 at, ImVec2 size) {
        ImGuizmo::BeginFrame();
        const bool drag = ctx.transformDrag && gizmoDragging_;
        const auto pivot = drag ? std::optional(ctx.transformTotal * ctx.transformDrag->pivot) : ctx.gizmoMatrix();
        if (ctx.view.tool == EditorContext::Tool::Select || !pivot || !ctx.editBlocked().empty() || size.x < 2 || size.y < 2) {
            if (gizmoDragging_) ctx.endTransform(), gizmoDragging_ = false;
            return false;
        }
        render::Camera c = ctx.viewCamera;
        c.jitter = glm::vec2(0), c.clipPlane = glm::vec4(0);
        const glm::mat4 view = c.view(), proj = c.projection(size.x / size.y);
        ImGuizmo::SetDrawlist(ImGui::GetWindowDrawList());
        ImGuizmo::SetRect(at.x, at.y, size.x, size.y);
        ImGuizmo::SetOrthographic(false);
        using Op = ImGuizmo::OPERATION;
        const Op op = ctx.view.tool == EditorContext::Tool::Move ? Op::TRANSLATE : ctx.view.tool == EditorContext::Tool::Rotate ? Op::ROTATE : Op::SCALE;
        float snap[3] = {0, 0, 0};
        const bool snapping = (op == Op::ROTATE && ctx.view.snapAngle) || (op == Op::SCALE && ctx.view.snapScale);
        if (snapping) snap[0] = snap[1] = snap[2] = op == Op::ROTATE ? ctx.view.angle : ctx.view.scaleStep;
        glm::mat4 m = *pivot;
        ImGuizmo::Manipulate(glm::value_ptr(view), glm::value_ptr(proj), op, ctx.view.local ? ImGuizmo::LOCAL : ImGuizmo::WORLD, glm::value_ptr(m), nullptr,
                             snapping ? snap : nullptr);
        if (ImGuizmo::IsUsing()) {
            if (!gizmoDragging_) {
                if (const auto why = ctx.beginTransform(*pivot); !why.empty()) return ctx.notify.error(why), true;
                gizmoDragging_ = true;
            }
            glm::mat4 total = m * glm::inverse(ctx.transformDrag->pivot);
            if (op == Op::TRANSLATE) {
                const ImVec2 mouse = ImGui::GetMousePos();
                if (ctx.view.surface || ImGui::IsKeyDown(ImGuiKey_V)) { // drop onto the surface under the cursor
                    if (const auto s = ctx.surfaceTotal({mouse.x, mouse.y})) total = *s;
                } else if (ctx.view.snapGrid && ctx.view.grid > 0) { // the pivot onto the world grid
                    const glm::vec3 p(total * ctx.transformDrag->pivot[3]);
                    total = glm::translate(glm::mat4(1), glm::round(p / ctx.view.grid) * ctx.view.grid - p) * total;
                }
            }
            if (total != ctx.transformTotal)
                if (const auto r = ctx.updateTransform(total); !r.ok) ctx.notify.error(r.error), ctx.endTransform(), gizmoDragging_ = false;
            return true;
        }
        if (gizmoDragging_) ctx.endTransform(), gizmoDragging_ = false; // released: one transaction (settle closes it)
        return ImGuizmo::IsOver();
    }

    // Left click selects (Shift adds, Ctrl toggles); a drag over empty space selects by box (Shift / Ctrl add).
    void selectInput(EditorContext& ctx, ImVec2 at) {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.KeyAlt) { // Alt + LMB orbits
            boxing_ = false;
            return;
        }
        if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) boxing_ = true, boxFrom_ = io.MouseClickedPos[0];
        if (!boxing_) return;
        const ImVec2 to = io.MousePos;
        const bool far = std::abs(to.x - boxFrom_.x) > 4 || std::abs(to.y - boxFrom_.y) > 4;
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (far) {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(boxFrom_, to, IM_COL32(80, 160, 255, 40));
                dl->AddRect(boxFrom_, to, IM_COL32(80, 160, 255, 200));
            }
            return;
        }
        boxing_ = false;
        const int mod = io.KeyCtrl ? 2 : io.KeyShift ? 1 : 0;
        if (far) ctx.boxSelect({boxFrom_.x, boxFrom_.y}, {to.x, to.y}, mod != 0);
        else if (!physicsQueryClick(ctx, {to.x, to.y})) ctx.clickSelect({to.x, to.y}, mod); // the Physics query tool takes clicks
        (void)at;
    }

    void showMenu(EditorContext& ctx, ImVec2 at, ImVec2 size) {
        ImGui::SetCursorScreenPos({at.x + size.x - 70, at.y + 4});
        if (ImGui::Button("Show")) ImGui::OpenPopup("##show");
        if (!ImGui::BeginPopup("##show")) return;
        auto& v = ctx.view;
        bool changed = false;
        changed |= ImGui::Checkbox("Markers", &v.showMarkers);
        ImGui::SetItemTooltip("Pure marker intros (object 0xFFFA) as cyan crosses.");
        changed |= ImGui::Checkbox("Triggers", &v.showTriggers);
        ImGui::SetItemTooltip("Script trigger volumes and planes (the runtime's own outlines).");
        changed |= ImGui::Checkbox("Lights", &v.showLights);
        ImGui::SetItemTooltip("Unit lights: a star at the light and its range as three circles.");
        changed |= ImGui::Checkbox("Water volumes", &v.showWater);
        ImGui::SetItemTooltip("Water volume bounds.");
        changed |= ImGui::Checkbox("Portals", &v.showPortals);
        ImGui::SetItemTooltip("Unit portal bounds (streaming connections).");
        if (changed) ctx.saveViewSettings();
        renderShowItems(ctx);
        physicsShowItems(ctx);
        ImGui::EndPopup();
    }

    bool gizmoDragging_ = false; // our transform drag is open
    bool boxing_ = false;
    ImVec2 boxFrom_{};
};

} // namespace

std::unique_ptr<Panel> makeViewportPanel() { return std::make_unique<ViewportPanel>(); }

} // namespace ou::editor
