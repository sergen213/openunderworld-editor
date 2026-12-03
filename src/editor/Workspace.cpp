// EditorApp's workspace: style, the menu bar, toolbar and status bar (all through the command registry), the dockspace
// with its default layout, the panels, the command palette.
#include <cstdio>
#include <filesystem>
#include <set>

#include <imgui.h>
#include <imgui_internal.h> // DockBuilder*, BeginViewportSideBar

#include "editor/EditorApp.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {

void EditorApp::applyStyle() {
    ImGuiIO& io = ImGui::GetIO();
    // A real UI typeface when the system has one; else ImGui's built-in bitmap font.
    for (const char* f : {"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
                          "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"})
        if (std::filesystem::exists(f) && io.Fonts->AddFontFromFileTTF(f, 16.0f)) break;
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 2, s.FrameRounding = 2, s.TabRounding = 2, s.GrabRounding = 2, s.ScrollbarRounding = 2;
    s.WindowBorderSize = 1, s.FrameBorderSize = 0, s.TabBorderSize = 0;
    s.FramePadding = {6, 4}, s.ItemSpacing = {8, 5}, s.WindowPadding = {8, 8};
    ImVec4* c = s.Colors; // the neutral greys of an engine editor, one blue accent
    const ImVec4 bg{0.09f, 0.09f, 0.10f, 1}, panel{0.13f, 0.13f, 0.14f, 1}, frame{0.18f, 0.18f, 0.19f, 1};
    const ImVec4 hover{0.26f, 0.26f, 0.28f, 1}, accent{0.16f, 0.45f, 0.82f, 1}, accentHi{0.24f, 0.55f, 0.92f, 1};
    c[ImGuiCol_WindowBg] = panel, c[ImGuiCol_ChildBg] = panel, c[ImGuiCol_PopupBg] = {0.11f, 0.11f, 0.12f, 0.98f};
    c[ImGuiCol_MenuBarBg] = bg, c[ImGuiCol_TitleBg] = bg, c[ImGuiCol_TitleBgActive] = bg, c[ImGuiCol_TitleBgCollapsed] = bg;
    c[ImGuiCol_Border] = {0.05f, 0.05f, 0.05f, 1};
    c[ImGuiCol_FrameBg] = frame, c[ImGuiCol_FrameBgHovered] = hover, c[ImGuiCol_FrameBgActive] = hover;
    c[ImGuiCol_Button] = frame, c[ImGuiCol_ButtonHovered] = hover, c[ImGuiCol_ButtonActive] = accent;
    c[ImGuiCol_Header] = {0.20f, 0.20f, 0.22f, 1}, c[ImGuiCol_HeaderHovered] = hover, c[ImGuiCol_HeaderActive] = accent;
    c[ImGuiCol_Tab] = bg, c[ImGuiCol_TabHovered] = hover, c[ImGuiCol_TabSelected] = panel, c[ImGuiCol_TabSelectedOverline] = accent;
    c[ImGuiCol_TabDimmed] = bg, c[ImGuiCol_TabDimmedSelected] = panel;
    c[ImGuiCol_CheckMark] = accentHi, c[ImGuiCol_SliderGrab] = accent, c[ImGuiCol_SliderGrabActive] = accentHi;
    c[ImGuiCol_DockingPreview] = {accent.x, accent.y, accent.z, 0.5f}, c[ImGuiCol_DockingEmptyBg] = {0, 0, 0, 0};
    c[ImGuiCol_SeparatorHovered] = accent, c[ImGuiCol_SeparatorActive] = accentHi, c[ImGuiCol_ResizeGripHovered] = accent;
    c[ImGuiCol_TextSelectedBg] = {accent.x, accent.y, accent.z, 0.45f}, c[ImGuiCol_NavCursor] = accentHi;
}

void EditorApp::drawUi() {
    ctx_.refreshInstances(); // panels read the index
    drawMenuBar();
    // keyboard shortcuts: never while typing into a field, nor while the game has the input (Play, viewport captured)
    if (!ImGui::GetIO().WantTextInput && !(ctx_.mode == Mode::Play && ctx_.gameInput) && !ctx_.flying && // WASD/QE fly
        !ctx_.orbiting &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) // nor under a dialog
        ctx_.commands.shortcuts(ctx_);
    drawToolbar();
    drawStatusBar();
    const ImGuiID dock = ImGui::GetID("OUEditorDockSpace");
    if (ctx_.resetLayout || !ImGui::DockBuilderGetNode(dock)) buildDefaultLayout(dock), ctx_.resetLayout = false;
    // The root fill of a passthru dockspace uses WindowBg even with the Viewport docked in its central node: transparent,
    // so the scene (drawn before the UI) shows through the Viewport; every other panel draws its own background.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    ImGui::DockSpaceOverViewport(dock, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
    ImGui::PopStyleColor();
    for (const auto& p : ctx_.panels) {
        if (!p->visible) continue;
        // A panel imgui.ini does not know yet (added in a later version): docked with a panel of its default slot.
        for (const auto& q : ctx_.panels)
            if (q != p && q->slot() == p->slot())
                if (const ImGuiWindow* w = ImGui::FindWindowByName(q->id().c_str()); w && w->DockId) {
                    ImGui::SetNextWindowDockID(w->DockId, ImGuiCond_FirstUseEver);
                    break;
                }
        p->draw(ctx_);
    }
    // A few frames after a default layout (a fresh dock node has no tab bar yet): bring each node's first panel to the
    // front (a new node shows the last window that began in it), the Viewport focused last so keys reach the scene.
    if (!focusTabs_.empty() && --focusDelay_ < 0) {
        for (const auto& id : focusTabs_)
            if (ImGuiWindow* w = ImGui::FindWindowByName(id.c_str()); w && w->DockNode && w->DockNode->TabBar)
                w->DockNode->TabBar->NextSelectedTabId = w->TabId;
        ImGui::SetWindowFocus("Viewport");
        focusTabs_.clear();
    }
    if (ctx_.showAbout) drawAbout();
    if (ctx_.showMetrics) ImGui::ShowMetricsWindow(&ctx_.showMetrics);
    ctx_.commands.drawPalette(ctx_);
    drawProjectUi();
    ctx_.settle();
}

void EditorApp::buildDefaultLayout(unsigned dock) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, vp->WorkSize);
    ImGuiID centre = dock;
    ImGuiID right = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, 0.24f, nullptr, &centre);
    ImGuiID rightBottom = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, 0.55f, nullptr, &right);
    ImGuiID bottom = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Down, 0.28f, nullptr, &centre);
    // Open by default: the core workspace. The other panels are docked in their slot but start closed (Window menu).
    static const std::set<std::string> kCore{"Viewport", "Outliner", "Details", "Content Browser", "Log", "History", "World Settings"};
    focusTabs_.clear();
    std::set<ImGuiID> nodes;
    for (const auto& p : ctx_.panels) {
        if (p->slot() == Panel::Slot::Floating) { // opened where it is used (Content Browser > Inspect)
            p->visible = false;
            continue;
        }
        const ImGuiID node = p->slot() == Panel::Slot::Right ? right : p->slot() == Panel::Slot::RightBottom ? rightBottom
                             : p->slot() == Panel::Slot::Bottom                                         ? bottom
                                                                                                        : centre;
        ImGui::DockBuilderDockWindow(p->id().c_str(), node);
        p->visible = kCore.contains(p->id());
        if (p->visible && nodes.insert(node).second && p->id() != "Viewport") focusTabs_.push_back(p->id());
    }
    ImGui::DockBuilderFinish(dock);
    focusTabs_.push_back("Viewport");
    focusDelay_ = 3; // a fresh node has no tab bar to select in for its first frames
}

void EditorApp::drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) return;
    CommandRegistry& c = ctx_.commands;
    const auto menu = [&](const char* name, std::initializer_list<const char*> ids) { // nullptr = separator
        if (!ImGui::BeginMenu(name)) return false;
        for (const char* id : ids) id ? c.menuItem(id, ctx_) : ImGui::Separator();
        return true;
    };
    if (menu("File", {"file.new-project", "file.open-project"})) {
        const auto recent = ctx_.recentProjects();
        if (ImGui::BeginMenu("Recent Projects", !recent.empty() && ctx_.mode == Mode::Edit)) {
            for (const auto& dir : recent)
                if (ImGui::MenuItem(dir.c_str()))
                    ctx_.confirmDiscard("opening another project", [dir](EditorContext& x) {
                        if (const auto why = x.openProject(dir); !why.empty()) x.notify.error(why);
                    });
            ImGui::EndMenu();
        }
        for (const char* id : std::initializer_list<const char*>{"file.save", "file.save-all", "file.close-project", nullptr, "file.open-level", "file.reload-level", nullptr,
                               "file.screenshot", nullptr, "file.exit"})
            id ? c.menuItem(id, ctx_) : ImGui::Separator();
        ImGui::EndMenu();
    }
    if (menu("Edit", {"edit.undo", "edit.redo", nullptr, "edit.duplicate", "edit.delete", "edit.rename", "edit.group", "edit.ungroup",
                      "edit.toggle-hidden", "edit.toggle-locked", nullptr, "edit.select-same-type", "edit.copy-key", "edit.clear-selection",
                      "edit.focus-selection"}))
        ImGui::EndMenu();
    if (menu("View", {"view.tool-select", "view.tool-move", "view.tool-rotate", "view.tool-scale", "view.toggle-space", nullptr, "view.snap-grid",
                      "view.snap-angle", "view.snap-scale", "view.surface-snap", "view.align-normal", nullptr, "view.frame-all",
                      "edit.focus-selection", "view.drop-to-surface"})) {
        if (ImGui::BeginMenu("Camera Bookmarks")) {
            for (int n = 1; n <= 9; ++n) c.menuItem("view.bookmark-recall-" + std::to_string(n), ctx_);
            ImGui::Separator();
            for (int n = 1; n <= 9; ++n) c.menuItem("view.bookmark-store-" + std::to_string(n), ctx_);
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        for (const auto& p : ctx_.panels)
            if (p->closable()) c.menuItem("window." + p->id(), ctx_);
        ImGui::Separator();
        c.menuItem("window.reset-layout", ctx_);
        ImGui::EndMenu();
    }
    if (menu("Play", {"play.play", "play.from-selection", "play.from-camera", "play.simulate", nullptr, "play.pause", "play.step", "play.restart",
                      nullptr, "play.stop", "play.stop-keep"}))
        ImGui::EndMenu();
    if (menu("Tools", {"tools.validate", "tools.palette", "tools.metrics"})) ImGui::EndMenu();
    if (menu("Help", {"help.about"})) ImGui::EndMenu();
    ImGui::EndMainMenuBar();
}

void EditorApp::drawToolbar() {
    const float h = ImGui::GetFrameHeight() + 10;
    if (!ImGui::BeginViewportSideBar("##toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, h, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    CommandRegistry& c = ctx_.commands;
    c.button("file.save", ctx_), ImGui::SameLine();
    c.button("edit.undo", ctx_), ImGui::SameLine();
    c.button("edit.redo", ctx_);
    ImGui::SameLine(0, 24);
    c.button("view.tool-select", ctx_, "Select"), ImGui::SameLine(0, 2);
    c.button("view.tool-move", ctx_, "Move"), ImGui::SameLine(0, 2);
    c.button("view.tool-rotate", ctx_, "Rotate"), ImGui::SameLine(0, 2);
    c.button("view.tool-scale", ctx_, "Scale"), ImGui::SameLine();
    c.button("view.toggle-space", ctx_, ctx_.view.local ? "Local" : "World"), ImGui::SameLine(0, 12);
    auto& v = ctx_.view;
    bool changed = false;
    const auto snapField = [&](const char* id, const char* cmd, float* value, float lo, float hi, const char* fmt) {
        c.button(cmd, ctx_, id), ImGui::SameLine(0, 2);
        ImGui::SetNextItemWidth(48);
        ImGui::PushID(cmd);
        changed |= ImGui::DragFloat("##v", value, lo, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp);
        ImGui::PopID();
        ImGui::SetItemTooltip("The step (the button turns snapping on or off).");
        ImGui::SameLine();
    };
    snapField("Grid", "view.snap-grid", &v.grid, 1, 10000, "%.0f");
    snapField("Angle", "view.snap-angle", &v.angle, 1, 180, "%.0f");
    snapField("Scale##snap", "view.snap-scale", &v.scaleStep, 0.01f, 10, "%.2f");
    c.button("view.surface-snap", ctx_, "Surface");
    if (changed) ctx_.saveViewSettings();
    ImGui::SameLine(0, 24);
    c.button("play.play", ctx_), ImGui::SameLine(0, 2);
    if (ImGui::ArrowButton("##playfrom", ImGuiDir_Down)) ImGui::OpenPopup("##playfrom");
    ImGui::SetItemTooltip("Play from: the level start, the selection or the ground below the camera.");
    if (ImGui::BeginPopup("##playfrom")) {
        for (const char* id : {"play.play", "play.from-selection", "play.from-camera"}) c.menuItem(id, ctx_);
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    c.button("play.simulate", ctx_), ImGui::SameLine();
    c.button("play.pause", ctx_, ctx_.paused ? "Resume" : "Pause"), ImGui::SameLine();
    c.button("play.step", ctx_), ImGui::SameLine();
    c.button("play.restart", ctx_), ImGui::SameLine();
    c.button("play.stop", ctx_), ImGui::SameLine(0, 2);
    c.button("play.stop-keep", ctx_, "Keep");
    ImGui::SameLine(0, 24);
    ImGui::SetNextItemWidth(90);
    const double lo = EditorContext::kMinTimeScale, hi = EditorContext::kMaxTimeScale;
    ImGui::SliderScalar("##time", ImGuiDataType_Double, &ctx_.timeScale, &lo, &hi, "x%.2f", ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ctx_.timeScale = 1;
    ImGui::SetItemTooltip("Time scale (0.1 - 4): scales the frame time fed to the simulation clock; each tick stays 1/60 s. Right-click: x1.");
    ImGui::SameLine(0, 24);
    ImGui::SetNextItemWidth(110);
    ImGui::SliderFloat("##speed", &ctx_.camera.speed, EditorCamera::kMinSpeed, EditorCamera::kMaxSpeed, "%.0f u/s", ImGuiSliderFlags_Logarithmic);
    ImGui::SetItemTooltip("Camera speed: fly speed (world units per second). The mouse wheel while holding the right button scales it; Shift = x4.");
    ImGui::End();
}

void EditorApp::openLog(Severity s) {
    if (Panel* p = ctx_.panel("Log")) p->visible = true, ImGui::SetWindowFocus(p->id().c_str());
    ctx_.logFocus = s;
}

void EditorApp::drawStatusBar() {
    if (!ImGui::BeginViewportSideBar("##status", ImGui::GetMainViewport(), ImGuiDir_Down, ImGui::GetFrameHeight(),
                                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar)) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginMenuBar()) {
        const char* mode = ctx_.mode == Mode::Edit ? "EDIT - authored level" : ctx_.mode == Mode::Play ? "PLAY - runtime" : "SIMULATE - runtime";
        ImGui::TextColored(modeColour(ctx_.mode == Mode::Edit, ctx_.mode == Mode::Play, ctx_.paused), "%s%s", mode, ctx_.paused ? " (paused)" : "");
        if (ctx_.mode != Mode::Edit) ImGui::SetItemTooltip("Changes the run makes are discarded at Stop (Stop and Keep keeps selected objects' moves).");
        ImGui::Separator();
        if (ctx_.project) ImGui::Text("%s%s", ctx_.project->name().c_str(), ctx_.dirty() ? "*" : "");
        else ImGui::TextDisabled("no project");
        if (ctx_.log) { // error / warning counters: click opens the Log showing only them
            const auto n = ctx_.log->counts();
            ImGui::Separator();
            for (const Severity s : {Severity::Error, Severity::Warning}) {
                const size_t k = n[size_t(s)];
                const ImVec4 c = !k ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : s == Severity::Error ? ImVec4(1, 0.42f, 0.4f, 1) : ImVec4(1, 0.8f, 0.35f, 1);
                ImGui::TextColored(c, "%zu %s", k, s == Severity::Error ? (k == 1 ? "error" : "errors") : (k == 1 ? "warning" : "warnings"));
                if (ImGui::IsItemClicked()) openLog(s);
                ImGui::SetItemTooltip("Log lines of this severity since start or the Log's Clear. Click: the Log panel, showing only them.");
            }
        }
        const auto& w = *ctx_.host->world;
        const app::HostContext& h = *ctx_.host;
        ImGui::Separator();
        ImGui::Text("%s | chapter %d | tick %llu", w.currentUnit().data.name.c_str(), w.chapter, (unsigned long long)w.ticks());
        ImGui::Separator();
        const float fps = ImGui::GetIO().Framerate;
        ImGui::Text("%.0f FPS %.2f ms", fps, fps > 0 ? 1000.0f / fps : 0.0f);
        ImGui::Separator();
        ImGui::Text("%s | %s", h.rendererName.c_str(), render::rtSummary(h.renderer->rtStatus(), render::RayTracing(h.gfx->rt), h.gfx->rtRays).c_str());
        ImGui::Separator();
        ImGui::Text("camera %.0f %.0f %.0f", ctx_.camera.position.x, ctx_.camera.position.y, ctx_.camera.position.z);
        if (const std::string& msg = ctx_.notify.status(Notifications::now()); !msg.empty()) ImGui::Separator(), ImGui::TextUnformatted(msg.c_str());
        ImGui::EndMenuBar();
    }
    ImGui::End();
}

void EditorApp::drawAbout() {
    ImGui::SetNextWindowSize({460, 0}, ImGuiCond_Appearing);
    if (ImGui::Begin("About OpenUnderworld Editor", &ctx_.showAbout, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        ImGui::TextUnformatted("OpenUnderworld Editor");
        ImGui::TextWrapped("A level and game editor running on the OpenUnderworld engine: the same World, renderers (OpenGL, "
                           "Vulkan with ray tracing), physics and SDL3 window as the game.");
        ImGui::Separator();
        ImGui::Text("Dear ImGui %s (MIT)", IMGUI_VERSION);
        ImGui::Text("Renderer: %s", ctx_.host->renderer->description().c_str());
    }
    ImGui::End();
}

} // namespace ou::editor
