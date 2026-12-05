// EditorApp's workspace: style, the menu bar, toolbar and status bar (all through the command registry), the dockspace
// with its default layout, the panels, the command palette.
#include <cstdio>
#include <filesystem>
#include <set>

#include <imgui.h>
#include <imgui_internal.h> // DockBuilder*, BeginViewportSideBar

#include "editor/Content.hpp"
#include "editor/GameWindow.hpp"
#include "editor/EditorApp.hpp"
#include "editor/Layouts.hpp"
#include "editor/Progress.hpp"
#include "editor/SearchEverywhere.hpp"
#include "editor/Themes.hpp"
#include "editor/Widgets.hpp"

namespace ou::editor {

void EditorApp::applyStyle() {
    ImGuiIO& io = ImGui::GetIO();
    // A real UI typeface when the system has one; else ImGui's built-in bitmap font.
    for (const char* f : {"/usr/share/fonts/noto/NotoSans-Regular.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
                          "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"})
        if (std::filesystem::exists(f) && io.Fonts->AddFontFromFileTTF(f, 16.0f)) break;
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 2, s.FrameRounding = 2, s.TabRounding = 2, s.GrabRounding = 2, s.ScrollbarRounding = 2;
    s.WindowBorderSize = 1, s.FrameBorderSize = 0, s.TabBorderSize = 0;
    s.FramePadding = {6, 4}, s.ItemSpacing = {8, 5}, s.WindowPadding = {8, 8};
    applyTheme(parseTheme(ctx_.prefs.get("/theme", std::string())).value_or(Theme::Dark)); // colours (Themes.cpp)
}

void EditorApp::drawUi() {
    ctx_.refreshInstances(); // panels read the index
    drawMenuBar();
    // Shift+Esc stops the agent even while its chat box has the keyboard (Esc alone is just a cancelled edit there).
    if (ImGui::GetIO().WantTextInput && ctx_.agent && ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ctx_.commands.execute("agent.stop", ctx_);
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
    drawSearch(ctx_);
    drawProjectUi();
    ctx_.settle();
}

void EditorApp::buildDefaultLayout(unsigned dock) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::DockBuilderRemoveNode(dock);
    ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dock, vp->WorkSize);
    ImGuiID centre = dock;
    // Open: the panels of the layout preset asked for (Layouts.cpp), else the core workspace. The other panels are docked
    // in their slot but start closed (Window menu).
    const std::set<std::string> open = takeLayoutPanels(ctx_);
    const bool chat = ctx_.prefs.get<std::string>("/layout/current", "") == "ai-assist"; // the AI Agent panel gets a wide, tall column
    ImGuiID right = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Right, chat ? 0.34f : 0.24f, nullptr, &centre);
    ImGuiID rightBottom = ImGui::DockBuilderSplitNode(right, ImGuiDir_Down, chat ? 0.25f : 0.55f, nullptr, &right);
    ImGuiID bottom = ImGui::DockBuilderSplitNode(centre, ImGuiDir_Down, 0.28f, nullptr, &centre);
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
        p->visible = open.contains(p->id());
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
        const bool editing = ctx_.mode == Mode::Edit;
        if (ImGui::BeginMenu("Recent Projects", !recent.empty() && editing)) {
            if (ImGui::IsWindowAppearing()) ctx_.pruneRecentProjects(); // gone ones leave the list (noted) from the next frame
            for (const auto& dir : recent)
                if (ImGui::MenuItem(dir.c_str()))
                    ctx_.confirmDiscard("opening another project", [dir](EditorContext& x) {
                        if (const auto why = x.openProject(dir); !why.empty()) x.notify.error(why);
                    });
            ImGui::EndMenu();
        }
        if (recent.empty() || !editing) ImGui::SetItemTooltip("%s", !editing ? "Stop Play / Simulate first." : "No project opened yet.");
        for (const char* id : std::initializer_list<const char*>{"file.start-screen", nullptr, "file.save", "file.save-as", "file.save-all",
                                                                "file.close-project", nullptr, "file.project-settings", "file.show-folder",
                                                                nullptr, "file.install-to-game", "file.update-installed", "file.export-package", "file.import-package",
                                                                nullptr, "file.open-level"})
            id ? c.menuItem(id, ctx_) : ImGui::Separator();
        // Recent levels and assets act as Search Everywhere's results do (one implementation).
        const auto recentMenu = [&](const char* name, SearchResult::Kind kind, const std::vector<std::string>& ids, const char* none) {
            const bool can = !ids.empty() && (kind != SearchResult::Kind::Level || editing);
            if (ImGui::BeginMenu(name, can)) {
                for (const auto& id : ids) {
                    const edit::Asset* a = kind == SearchResult::Kind::Asset && ctx_.content ? ctx_.content->catalog.find(id) : nullptr;
                    if (ImGui::MenuItem((std::string(a ? a->name : id) + "##" + id).c_str()))
                        if (const auto why = activate(ctx_, {kind, id, "", id}); !why.empty()) ctx_.notify.error(why);
                    if (a) ImGui::SetItemTooltip("%s", a->id.c_str());
                }
                ImGui::EndMenu();
            }
            if (!can) ImGui::SetItemTooltip("%s", ids.empty() ? none : "Stop Play / Simulate first.");
        };
        recentMenu("Recent Levels", SearchResult::Kind::Level, ctx_.prefs.recent("/recent/levels"), "No level opened yet.");
        recentMenu("Recent Assets", SearchResult::Kind::Asset, ctx_.prefs.recent("/content/recent"), "No asset placed, opened or found yet.");
        for (const char* id : std::initializer_list<const char*>{"file.reload-level", nullptr, "file.screenshot", nullptr, "file.exit"})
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
        layoutMenu(ctx_);
        if (ImGui::BeginMenu("Theme")) {
            for (const auto& t : themes()) c.menuItem(std::string("view.theme-") + t.id, ctx_);
            ImGui::EndMenu();
        }
        c.menuItem("window.reset-layout", ctx_);
        ImGui::EndMenu();
    }
    if (menu("Play", {"play.play", "play.from-selection", "play.from-camera", "play.simulate", nullptr, "play.pause", "play.step", "play.restart",
                      nullptr, "play.stop", "play.stop-keep", nullptr, "play.game", "play.game-from-selection", "play.game-from-camera",
                      "play.game-stop", "play.game-focus", "play.installed-game"}))
        ImGui::EndMenu();
    if (menu("Tools", {"tools.search", "tools.palette", nullptr, "tools.validate", "tools.metrics"})) ImGui::EndMenu();
    if (menu("Agent", {"agent.open-panel", "agent.new-chat", "agent.attach-screenshot", nullptr, "agent.session-start", "agent.session-stop", nullptr, "agent.mode-read-only", "agent.mode-ask", "agent.mode-auto", nullptr, "agent.pause", "agent.stop", nullptr, "agent.copy-mcp-config"}))
        ImGui::EndMenu();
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
    c.button("play.game", ctx_, "Play in Game"), ImGui::SameLine(0, 2);
    c.button("play.game-stop", ctx_, "Stop Game");
    if (ctx_.gameWin && ctx_.gameWin->state != GameWindow::State::None) ImGui::SameLine(), ImGui::TextDisabled("game %s", ctx_.gameWin->status().c_str());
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
                const ImVec4 c = !k ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : themeColour(s == Severity::Error ? Tone::Error : Tone::Warning);
                ImGui::TextColored(c, "%zu %s", k, s == Severity::Error ? (k == 1 ? "error" : "errors") : (k == 1 ? "warning" : "warnings"));
                if (ImGui::IsItemClicked()) ctx_.openLog(s);
                ImGui::SetItemTooltip("Log lines of this severity since start or the Log's Clear. Click: the Log panel, showing only them.");
            }
        }
        drawProgress(ctx_); // long operations (Progress.hpp)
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
