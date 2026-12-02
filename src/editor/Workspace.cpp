// EditorApp's workspace: menu bar, toolbar, status bar, the dockspace with its default layout, and the panels. Every
// control here acts on the live engine (HostContext) or the editor's own state; none is a placeholder.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include <imgui.h>
#include <imgui_internal.h> // DockBuilder*, BeginViewportSideBar
#include <imgui_stdlib.h>

#include "editor/EditorApp.hpp"
#include "game/Progress.hpp"

namespace ou::editor {
namespace {

constexpr const char* kViewport = "Viewport";
constexpr std::array<double, 6> kTimeScales{0.125, 0.25, 0.5, 1.0, 2.0, 4.0};

bool matches(const std::string& text, const std::string& filter) {
    if (filter.empty()) return true;
    const auto lower = [](std::string s) {
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return s;
    };
    return lower(text).find(lower(filter)) != std::string::npos;
}

void disabledTip(bool disabled, const char* why) {
    if (disabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", why);
}

const char* kindName(script::Kind k) {
    static constexpr const char* names[] = {"Volume", "Plane", "Switch", "Door", "Scripted"};
    return size_t(k) < std::size(names) ? names[size_t(k)] : "?";
}

void vec3Row(const char* label, glm::vec3 v) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn(), ImGui::TextUnformatted(label);
    ImGui::TableNextColumn(), ImGui::Text("%.1f  %.1f  %.1f", v.x, v.y, v.z);
}
template <class... A> void textRow(const char* label, const char* fmt, A... a) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn(), ImGui::TextUnformatted(label);
    ImGui::TableNextColumn(), ImGui::Text(fmt, a...);
}

} // namespace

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
    // panel windows read the world: fetch the log first (cheap), then lay out
    logFetched_ = log_ ? log_->fetch(logFetched_, logLines_) : 0;
    refreshIntros();
    drawMenuBar();
    drawToolbar();
    drawStatusBar();
    const ImGuiID dock = ImGui::GetID("OUEditorDockSpace");
    if (resetLayout_ || !ImGui::DockBuilderGetNode(dock)) buildDefaultLayout(dock), resetLayout_ = false;
    // The root fill of a passthru dockspace uses WindowBg even with the Viewport docked in its central node: transparent,
    // so the scene (drawn before the UI) shows through the Viewport; every other panel draws its own background.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 0));
    ImGui::DockSpaceOverViewport(dock, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);
    ImGui::PopStyleColor();
    drawViewport();
    if (open_[Outliner]) drawOutliner();
    if (open_[Details]) drawDetails();
    if (open_[ContentBrowser]) drawContentBrowser();
    if (open_[Log]) drawLog();
    if (open_[WorldSettings]) drawWorldSettings();
    if (showAbout_) drawAbout();
    if (showMetrics_) ImGui::ShowMetricsWindow(&showMetrics_);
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
    ImGui::DockBuilderDockWindow(kViewport, centre);
    ImGui::DockBuilderDockWindow(kPanelNames[Outliner], right);
    ImGui::DockBuilderDockWindow(kPanelNames[Details], rightBottom);
    ImGui::DockBuilderDockWindow(kPanelNames[WorldSettings], rightBottom);
    ImGui::DockBuilderDockWindow(kPanelNames[ContentBrowser], bottom);
    ImGui::DockBuilderDockWindow(kPanelNames[Log], bottom);
    ImGui::DockBuilderFinish(dock);
    open_.fill(true);
}

void EditorApp::drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) return;
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Open Level...")) open_[ContentBrowser] = true, ImGui::SetWindowFocus(kPanelNames[ContentBrowser]);
        if (ImGui::MenuItem("Reload Level", nullptr, false, mode_ == Mode::Edit)) openLevel(host_->world->currentUnit().data.name);
        ImGui::Separator();
        if (ImGui::MenuItem("Save Screenshot", "F12")) host_->screenshot("ou-editor-" + std::to_string(frames_) + ".ppm");
        ImGui::Separator();
        if (ImGui::MenuItem("Exit")) host_->quit();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
        if (ImGui::MenuItem("Clear Selection", nullptr, false, selection_ >= 0 || !selectedUnit_.empty())) selection_ = -1, selectedUnit_.clear();
        if (ImGui::MenuItem("Focus Selection", "F", false, selectionPosition().has_value())) focusSelection();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Window")) {
        for (size_t i = 0; i < kPanels; ++i) ImGui::MenuItem(kPanelNames[i], nullptr, &open_[i]);
        ImGui::Separator();
        if (ImGui::MenuItem("Reset Layout")) resetLayout_ = true;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Play")) {
        if (ImGui::MenuItem("Play", "Alt+P", false, mode_ == Mode::Edit)) play(Mode::Play);
        if (ImGui::MenuItem("Simulate", "Alt+S", false, mode_ == Mode::Edit)) play(Mode::Simulate);
        if (ImGui::MenuItem(paused_ ? "Resume" : "Pause", "Pause", false, mode_ != Mode::Edit)) togglePause();
        if (ImGui::MenuItem("Step One Tick", nullptr, false, mode_ != Mode::Edit && paused_)) stepPending_ = true;
        if (ImGui::MenuItem("Stop", "Esc", false, mode_ != Mode::Edit)) stop();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Tools")) {
        ImGui::MenuItem("UI Metrics", nullptr, &showMetrics_);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        if (ImGui::MenuItem("About OpenUnderworld Editor")) showAbout_ = true;
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
    // menu shortcuts, outside text fields and the game's input
    if (!ImGui::GetIO().WantTextInput && !(mode_ == Mode::Play && gameInput_)) {
        if (ImGui::IsKeyChordPressed(ImGuiMod_Alt | ImGuiKey_P) && mode_ == Mode::Edit) play(Mode::Play);
        if (ImGui::IsKeyChordPressed(ImGuiMod_Alt | ImGuiKey_S) && mode_ == Mode::Edit) play(Mode::Simulate);
        if (ImGui::IsKeyPressed(ImGuiKey_Pause)) togglePause();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && mode_ != Mode::Edit) stop();
        if (ImGui::IsKeyPressed(ImGuiKey_F12, false)) host_->screenshot("ou-editor-" + std::to_string(frames_) + ".ppm");
        if (ImGui::IsKeyPressed(ImGuiKey_F, false) && !flying_ && selectionPosition()) focusSelection();
    }
}

void EditorApp::drawToolbar() {
    const float h = ImGui::GetFrameHeight() + 10;
    if (!ImGui::BeginViewportSideBar("##toolbar", ImGui::GetMainViewport(), ImGuiDir_Up, h, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }
    const bool editing = mode_ == Mode::Edit;
    ImGui::BeginDisabled(!editing);
    if (ImGui::Button("Play")) play(Mode::Play);
    ImGui::SetItemTooltip("Play in the viewport (Alt+P): the world ticks with game input; click the viewport to control Lara, "
                          "Shift+F1 releases the mouse, Esc stops. Stop restores the world as it was.");
    ImGui::SameLine();
    if (ImGui::Button("Simulate")) play(Mode::Simulate);
    ImGui::SetItemTooltip("Simulate (Alt+S): physics, scripts and AI tick without player input; the editor camera stays free.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(editing);
    if (ImGui::Button(paused_ ? "Resume" : "Pause")) togglePause();
    disabledTip(editing, "Nothing is running: Play or Simulate first.");
    ImGui::SameLine();
    ImGui::BeginDisabled(!paused_);
    if (ImGui::Button("Step")) stepPending_ = true;
    disabledTip(!editing && !paused_, "Pause first: Step runs exactly one 1/60 s tick.");
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Stop")) stop();
    disabledTip(editing, "Nothing is running.");
    ImGui::EndDisabled();
    ImGui::SameLine(0, 24);
    ImGui::SetNextItemWidth(90);
    char label[16];
    std::snprintf(label, sizeof label, "x%g", timeScale_);
    if (ImGui::BeginCombo("Time scale", label)) {
        for (const double t : kTimeScales) {
            std::snprintf(label, sizeof label, "x%g", t);
            if (ImGui::Selectable(label, t == timeScale_)) timeScale_ = t;
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Scales the frame time fed to the simulation clock; each tick stays 1/60 s.");
    ImGui::SameLine(0, 24);
    ImGui::SetNextItemWidth(160);
    ImGui::SliderFloat("Camera speed", &cam_.speed, EditorCamera::kMinSpeed, EditorCamera::kMaxSpeed, "%.0f u/s", ImGuiSliderFlags_Logarithmic);
    ImGui::SetItemTooltip("Fly speed (world units per second). The mouse wheel while holding the right button scales it; Shift = x4.");
    ImGui::End();
}

void EditorApp::drawStatusBar() {
    if (!ImGui::BeginViewportSideBar("##status", ImGui::GetMainViewport(), ImGuiDir_Down, ImGui::GetFrameHeight(),
                                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar)) {
        ImGui::End();
        return;
    }
    if (ImGui::BeginMenuBar()) {
        const char* mode = mode_ == Mode::Edit ? "EDIT" : mode_ == Mode::Play ? "PLAY" : "SIMULATE";
        const ImVec4 colour = mode_ == Mode::Edit ? ImVec4(0.7f, 0.7f, 0.7f, 1) : ImVec4(0.35f, 0.85f, 0.35f, 1);
        ImGui::TextColored(colour, "%s%s", mode, paused_ ? " (paused)" : "");
        const auto& w = *host_->world;
        ImGui::Separator();
        ImGui::Text("%s | chapter %d | tick %llu", w.currentUnit().data.name.c_str(), w.chapter, (unsigned long long)w.ticks());
        ImGui::Separator();
        const float fps = ImGui::GetIO().Framerate;
        ImGui::Text("%.0f FPS %.2f ms", fps, fps > 0 ? 1000.0f / fps : 0.0f);
        ImGui::Separator();
        ImGui::Text("%s | %s", host_->rendererName.c_str(),
                    render::rtSummary(host_->renderer->rtStatus(), render::RayTracing(host_->gfx->rt), host_->gfx->rtRays).c_str());
        ImGui::Separator();
        ImGui::Text("camera %.0f %.0f %.0f", cam_.position.x, cam_.position.y, cam_.position.z);
        ImGui::EndMenuBar();
    }
    ImGui::End();
}

void EditorApp::drawViewport() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
    ImGui::SetNextWindowBgAlpha(0);
    ImGui::Begin(kViewport, nullptr, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    const ImVec2 at = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
    viewportRect_ = {at.x, at.y, size.x, size.y};
    ImGui::InvisibleButton("##scene", {std::max(1.0f, size.x), std::max(1.0f, size.y)},
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    viewportHovered_ = ImGui::IsItemHovered();
    // The scene's rectangle in window pixels. A new size rebuilds the renderer's targets (a GPU wait): not while a
    // splitter or window is being dragged, only once the mouse is released.
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    const render::ScreenRect want{int(std::lround(at.x * scale.x)), int(std::lround(at.y * scale.y)),
                                  std::max(1, int(std::lround(size.x * scale.x))), std::max(1, int(std::lround(size.y * scale.y)))};
    const bool dragging = ImGui::IsMouseDown(ImGuiMouseButton_Left) && !viewportHovered_;
    if (!sceneRect_ || (!dragging && (sceneRect_->x != want.x || sceneRect_->y != want.y || sceneRect_->width != want.width ||
                                       sceneRect_->height != want.height)))
        sceneRect_ = want;
    // what the viewport is doing, top-left
    ImGui::SetCursorScreenPos({at.x + 8, at.y + 6});
    if (mode_ == Mode::Play)
        ImGui::TextColored({1, 1, 1, 0.85f}, gameInput_ ? "PLAY - Shift+F1 releases the mouse, Esc stops" : "PLAY - click to control Lara, Esc stops");
    else
        ImGui::TextColored({1, 1, 1, 0.85f}, "%s - RMB+WASD/QE fly, wheel: speed %.0f | MMB pan | Alt+LMB orbit",
                           mode_ == Mode::Edit ? "Perspective" : "SIMULATE", cam_.speed);
    ImGui::End();
}

void EditorApp::drawOutliner() {
    if (!ImGui::Begin(kPanelNames[Outliner], &open_[Outliner])) return ImGui::End();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##filter", "Search units and objects", &outlinerFilter_);
    const auto& w = *host_->world;
    if (ImGui::BeginChild("##tree")) {
        for (const auto& u : w.units()) {
            const std::string& name = u.data.name;
            const bool current = &u == &w.currentUnit();
            const auto rows = intros_.find(name);
            const size_t count = rows == intros_.end() ? 0 : rows->second.size();
            ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | (current ? ImGuiTreeNodeFlags_DefaultOpen : 0);
            if (selectedUnit_ == name) f |= ImGuiTreeNodeFlags_Selected;
            const bool open = ImGui::TreeNodeEx(name.c_str(), f, "%s  (%zu)%s", name.c_str(), count, current ? "  Lara" : "");
            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) selectedUnit_ = name, selection_ = -1;
            if (!open) continue;
            if (count) {
                // filtered rows through a clipper: a unit has up to a few thousand intros
                std::vector<const IntroRow*> shown;
                for (const auto& r : rows->second)
                    if (matches(r.name + " " + std::to_string(r.uid), outlinerFilter_)) shown.push_back(&r);
                ImGuiListClipper clip;
                clip.Begin(int(shown.size()));
                while (clip.Step())
                    for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                        const IntroRow& r = *shown[size_t(i)];
                        ImGui::PushID(r.uid);
                        const std::string label = r.name + "  [" + std::to_string(r.uid) + "]";
                        if (ImGui::Selectable(label.c_str(), selection_ == r.uid)) selection_ = r.uid, selectedUnit_.clear();
                        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) focusSelection();
                        ImGui::PopID();
                    }
            }
            ImGui::TreePop();
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

void EditorApp::drawDetails() {
    if (!ImGui::Begin(kPanelNames[Details], &open_[Details])) return ImGui::End();
    const auto& w = *host_->world;
    const script::Object* o = selectedObject();
    if (const IntroRow* r = selectedIntro(); r || o) {
        ImGui::TextUnformatted(r ? r->name.c_str() : o->name.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Focus")) focusSelection();
        if (ImGui::BeginTable("##details", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, 120);
            textRow("Unique id", "%d", selection_);
            textRow("Unit", "%s", r ? r->unit.c_str() : o->unit.c_str());
            if (r) {
                textRow("Object type", "%u", unsigned(r->objectId));
                vec3Row("Position", r->pos);
                vec3Row("Rotation (deg)", glm::degrees(r->rot));
                vec3Row("Scale", r->scale);
                textRow("Intro script", r->scriptId ? "section %u" : "none", r->scriptId);
            }
            if (o) {
                textRow("Script kind", "%s", kindName(o->kind));
                if (const auto at = w.objectOrigin(o->uid)) vec3Row("Origin now", *at);
            } else {
                textRow("Script object", "%s", "none (not scripted, or the world has not ticked into this unit yet)");
            }
            const auto m = host_->objectMeshes->find(selection_);
            textRow("Render meshes", "%zu", m == host_->objectMeshes->end() ? size_t(0) : m->second.size());
            ImGui::EndTable();
        }
        ImGui::TextDisabled("Read-only: editing comes with the edit data model (milestone 2).");
    } else if (!selectedUnit_.empty()) {
        const auto& units = w.units();
        const auto it = std::ranges::find_if(units, [&](const auto& u) { return u.data.name == selectedUnit_; });
        if (it == units.end()) {
            ImGui::TextDisabled("%s is no longer loaded.", selectedUnit_.c_str());
        } else if (ImGui::BeginTable("##unit", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
            const size_t index = size_t(it - units.begin());
            ImGui::TableSetupColumn("Property", ImGuiTableColumnFlags_WidthFixed, 120);
            textRow("Unit", "%s", it->data.name.c_str());
            vec3Row("Offset", it->offset);
            if (index < host_->unitMeshes->size())
                textRow("Scene meshes", "%u from %u", (*host_->unitMeshes)[index].second, (*host_->unitMeshes)[index].first);
            textRow("Portals", "%zu", it->data.portals.size());
            for (const auto& p : it->data.portals) textRow("", "-> %s", p.toUnit.c_str());
            textRow("Checkpoints", "%zu", it->data.checkpoints.size());
            textRow("Music", "%s", it->data.music.empty() ? "-" : it->data.music.c_str());
            textRow("Sky dome", "%s", it->data.skyObject.empty() ? "-" : it->data.skyObject.c_str());
            ImGui::EndTable();
        }
    } else {
        ImGui::TextDisabled("Select a unit or an object in the Outliner.");
    }
    ImGui::End();
}

void EditorApp::drawContentBrowser() {
    if (!ImGui::Begin(kPanelNames[ContentBrowser], &open_[ContentBrowser])) return ImGui::End();
    ImGui::SetNextItemWidth(260);
    ImGui::InputTextWithHint("##cfilter", "Search", &contentFilter_);
    if (ImGui::BeginTabBar("##content")) {
        if (ImGui::BeginTabItem("Levels")) {
            ImGui::TextDisabled("Double-click opens the unit (the world reloads there).");
            if (ImGui::BeginTable("##levels", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Unit"), ImGui::TableSetupColumn("Source"), ImGui::TableHeadersRow();
                std::set<std::string> listed;
                const auto row = [&](const std::string& unit, const std::string& source) {
                    if (!listed.insert(unit).second || !matches(unit, contentFilter_)) return;
                    ImGui::TableNextRow(), ImGui::TableNextColumn();
                    if (ImGui::Selectable(unit.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick) &&
                        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                        openLevel(unit);
                    ImGui::TableNextColumn(), ImGui::TextDisabled("%s", source.c_str());
                };
                for (size_t c = 0; c < game::kChapters.size(); ++c) row(std::string(game::kChapters[c].unit), "chapter " + std::to_string(c) + " start");
                for (const auto& u : host_->world->units()) {
                    row(u.data.name, "loaded");
                    for (const auto& p : u.data.portals) row(p.toUnit, "portal from " + u.data.name);
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Object types")) {
            ImGui::TextDisabled("objectlist.txt: %zu object types (read-only).", objectList_.size());
            if (ImGui::BeginTable("##types", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, 60), ImGui::TableSetupColumn("Name"), ImGui::TableHeadersRow();
                for (const auto& [id, name] : objectList_) {
                    if (!matches(name, contentFilter_)) continue;
                    ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::Text("%u", unsigned(id));
                    ImGui::TableNextColumn(), ImGui::TextUnformatted(name.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::End();
}

void EditorApp::drawLog() {
    if (!ImGui::Begin(kPanelNames[Log], &open_[Log])) return ImGui::End();
    ImGui::SetNextItemWidth(260);
    ImGui::InputTextWithHint("##lfilter", "Filter", &logFilter_);
    static constexpr const char* kSev[] = {"Info", "Warnings", "Errors"};
    for (int i = 0; i < 3; ++i) ImGui::SameLine(), ImGui::Checkbox(kSev[i], &logShow_[size_t(i)]);
    ImGui::SameLine();
    std::vector<const LogLine*> shown;
    for (const auto& l : logLines_)
        if (logShow_[size_t(l.severity)] && matches(l.text, logFilter_)) shown.push_back(&l);
    if (ImGui::Button("Copy")) {
        std::string all;
        for (const LogLine* l : shown) all += l->text + "\n";
        ImGui::SetClipboardText(all.c_str());
    }
    ImGui::SetItemTooltip("Copies the lines shown (filter applied) to the clipboard.");
    ImGui::SameLine();
    if (ImGui::Button("Clear")) logLines_.clear(), shown.clear();
    ImGui::SameLine();
    ImGui::Checkbox("Auto-scroll", &logAutoScroll_);
    if (!log_) ImGui::TextDisabled("stderr could not be captured: the log goes to the terminal only.");
    if (ImGui::BeginChild("##lines", {0, 0}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGuiListClipper clip;
        clip.Begin(int(shown.size()));
        while (clip.Step())
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const LogLine& l = *shown[size_t(i)];
                const ImVec4 c = l.severity == Severity::Error ? ImVec4(1, 0.42f, 0.4f, 1) : l.severity == Severity::Warning ? ImVec4(1, 0.8f, 0.35f, 1) : ImVec4(0.85f, 0.85f, 0.85f, 1);
                ImGui::TextColored(c, "%s", l.text.c_str());
            }
        if (logAutoScroll_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20) ImGui::SetScrollHereY(1);
    }
    ImGui::EndChild();
    ImGui::End();
}

void EditorApp::drawWorldSettings() {
    if (!ImGui::Begin(kPanelNames[WorldSettings], &open_[WorldSettings])) return ImGui::End();
    const auto& w = *host_->world;
    ImGui::Text("Unit: %s", w.currentUnit().data.name.c_str());
    ImGui::Text("Chapter %d | tick %llu | %zu units loaded%s", w.chapter, (unsigned long long)w.ticks(), w.units().size(),
                w.streaming() ? " (streaming)" : "");
    if (ImGui::CollapsingHeader("Loaded units", ImGuiTreeNodeFlags_DefaultOpen) && ImGui::BeginTable("##units", 3, ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Unit"), ImGui::TableSetupColumn("Offset"), ImGui::TableSetupColumn("Meshes"), ImGui::TableHeadersRow();
        for (size_t i = 0; i < w.units().size(); ++i) {
            const auto& u = w.units()[i];
            ImGui::TableNextRow(), ImGui::TableNextColumn(), ImGui::TextUnformatted(u.data.name.c_str());
            ImGui::TableNextColumn(), ImGui::Text("%.0f %.0f %.0f", u.offset.x, u.offset.y, u.offset.z);
            ImGui::TableNextColumn(), ImGui::Text("%u", i < host_->unitMeshes->size() ? (*host_->unitMeshes)[i].second : 0u);
        }
        ImGui::EndTable();
    }
    if (ImGui::CollapsingHeader("Load level", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SetNextItemWidth(200);
        const std::string preview = "Chapter " + std::to_string(chapterChoice_) + ": " + std::string(game::kChapters[size_t(chapterChoice_)].unit);
        if (ImGui::BeginCombo("##chapter", preview.c_str())) {
            for (int c = 0; c < int(game::kChapters.size()); ++c) {
                const std::string l = "Chapter " + std::to_string(c) + ": " + std::string(game::kChapters[size_t(c)].unit);
                if (ImGui::Selectable(l.c_str(), c == chapterChoice_)) chapterChoice_ = c;
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Start chapter")) stop(), selection_ = -1, selectedUnit_.clear(), host_->startChapter(chapterChoice_);
        ImGui::SetItemTooltip("New Game's chapter start: its first unit, gear and intro.");
        ImGui::SetNextItemWidth(200);
        ImGui::InputTextWithHint("##unit", "unit, e.g. l2_cliffclimb", &openUnitText_);
        ImGui::SameLine();
        ImGui::BeginDisabled(openUnitText_.empty());
        if (ImGui::Button("Open unit")) openLevel(openUnitText_);
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Loads pc-w\\<unit>.drm at its player start (the log says why when it cannot).");
    }
    ImGui::End();
}

void EditorApp::drawAbout() {
    ImGui::SetNextWindowSize({460, 0}, ImGuiCond_Appearing);
    if (ImGui::Begin("About OpenUnderworld Editor", &showAbout_, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        ImGui::TextUnformatted("OpenUnderworld Editor");
        ImGui::TextWrapped("A level and game editor running on the OpenUnderworld engine: the same World, renderers (OpenGL, "
                           "Vulkan with ray tracing), physics and SDL3 window as the game.");
        ImGui::Separator();
        ImGui::Text("Dear ImGui %s (MIT)", IMGUI_VERSION);
        ImGui::Text("Renderer: %s", host_->renderer->description().c_str());
    }
    ImGui::End();
}

} // namespace ou::editor
