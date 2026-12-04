// The project dialogs (New / Open / Save As, with path validation), the start screen and the modal prompt (unsaved
// changes, recovery, names).
#include <chrono>
#include <filesystem>
#include <format>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorApp.hpp"
#include "editor/Themes.hpp"

namespace ou::editor {

void EditorApp::drawProjectUi() {
    using D = EditorContext::ProjectDialog;
    if (ctx_.projectDialog != D::None) {
        const bool creating = ctx_.projectDialog == D::New, saving = ctx_.projectDialog == D::SaveAs;
        const char* title = creating ? "New Project" : saving ? "Save Project As" : "Open Project";
        if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title), dialogError_.clear();
        ImGui::SetNextWindowSize({620, 0}, ImGuiCond_Appearing);
        bool open = true;
        if (ImGui::BeginPopupModal(title, &open)) {
            ImGui::TextWrapped(creating ? "A project is a directory of level override documents; the game data is never written."
                               : saving ? "A new directory for the project, unsaved edits included; it becomes the open project "
                                          "(the current directory stays as it was last saved)."
                                        : "Open a project directory (it holds project.json).");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::InputTextWithHint("##dir", "/absolute/path/to/project", &dialogDir_);
            if (creating) ImGui::SetNextItemWidth(-FLT_MIN), ImGui::InputTextWithHint("##name", "Name (default: the directory's name)", &dialogName_);
            if (!creating && !saving) {
                const auto recent = ctx_.recentProjects();
                if (!recent.empty()) ImGui::SeparatorText("Recent");
                for (const auto& r : recent)
                    if (ImGui::Selectable(r.c_str(), r == dialogDir_)) dialogDir_ = r;
            }
            const auto gameDir = ctx_.gameDir.empty() && ctx_.project ? ctx_.project->gameDir() : ctx_.gameDir;
            const std::string problem = creating || saving ? edit::newProjectProblem(dialogDir_, gameDir) : edit::openProjectProblem(dialogDir_);
            if (!problem.empty()) ImGui::TextColored(themeColour(Tone::Warning), "%s", problem.c_str());
            if (!dialogError_.empty()) ImGui::TextColored(themeColour(Tone::Error), "%s", dialogError_.c_str());
            ImGui::BeginDisabled(!problem.empty());
            if (ImGui::Button(creating ? "Create" : saving ? "Save" : "Open")) {
                dialogError_ = creating ? ctx_.newProject(dialogDir_, dialogName_) : saving ? ctx_.saveProjectAs(dialogDir_) : ctx_.openProject(dialogDir_);
                if (dialogError_.empty()) ImGui::CloseCurrentPopup(), ctx_.projectDialog = D::None;
            }
            if (!problem.empty()) ImGui::SetItemTooltip("%s", problem.c_str());
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup(), ctx_.projectDialog = D::None;
            ImGui::EndPopup();
        }
        if (!open) ctx_.projectDialog = D::None;
    } else if (ctx_.startScreen) {
        drawStartScreen();
    }
    if (ctx_.prompt) {
        EditorContext::Prompt& p = *ctx_.prompt;
        const std::string id = p.title + "##prompt";
        if (!ImGui::IsPopupOpen(id.c_str())) ImGui::OpenPopup(id.c_str());
        ImGui::SetNextWindowSize({520, 0}, ImGuiCond_Appearing);
        std::optional<size_t> pressed;
        bool open = true;
        if (ImGui::BeginPopupModal(id.c_str(), &open)) {
            ImGui::TextWrapped("%s", p.message.c_str());
            if (p.input) {
                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::InputText("##text", &p.text, ImGuiInputTextFlags_EnterReturnsTrue)) pressed = 0;
            }
            for (size_t i = 0; i < p.buttons.size(); ++i) {
                if (i) ImGui::SameLine();
                if (ImGui::Button(p.buttons[i].c_str())) pressed = i;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) pressed = p.buttons.size() - 1;
            if (pressed) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (!open) pressed = p.buttons.size() - 1; // closed = the last (cancel / ignore)
        if (pressed) {
            auto done = std::move(p.done);
            const std::string text = p.text;
            ctx_.prompt.reset(); // done may set another prompt
            if (done) done(ctx_, *pressed, text);
        }
    }
}

// Unreal's project browser in small: shown at start without a project (preference "startScreen") and by File > Start
// Screen. Every way out closes it; New / Open hand over to the project dialogs.
void EditorApp::drawStartScreen() {
    struct Entry {
        std::string dir, name, detail;
    };
    static std::vector<Entry> entries; // read when the window appears (project.json of each, not every frame)
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({760, 520}, ImGuiCond_Appearing);
    ImGui::SetNextWindowFocus();
    bool open = true;
    if (ImGui::Begin("Start##startScreen", &open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings)) {
        if (ImGui::IsWindowAppearing()) {
            ctx_.pruneRecentProjects();
            entries.clear();
            for (const auto& dir : ctx_.recentProjects()) {
                Entry e{dir, std::filesystem::path(dir).filename().string(), ""};
                try {
                    const auto info = edit::Project::info(dir);
                    e.name = info.name, e.detail = info.description;
                } catch (const std::exception& ex) {
                    e.detail = ex.what();
                }
                if (const int64_t t = ctx_.prefs.projectOpened(dir))
                    e.detail = std::format("opened {:%Y-%m-%d %H:%M}", std::chrono::floor<std::chrono::minutes>(std::chrono::sys_seconds(std::chrono::seconds(t)))) +
                               (e.detail.empty() ? "" : "  " + e.detail);
                entries.push_back(std::move(e));
            }
        }
        ImGui::TextUnformatted("OpenUnderworld Editor");
        ImGui::TextDisabled("Open a recent project, make a new one, or continue without one (the game data's own levels).");
        ImGui::SeparatorText("Recent Projects");
        if (ImGui::BeginChild("##recent", {0, -ImGui::GetFrameHeightWithSpacing() * 2.2f}, ImGuiChildFlags_Borders)) {
            if (entries.empty()) ImGui::TextDisabled("None yet: New Project... makes one.");
            for (const auto& e : entries) {
                ImGui::PushID(e.dir.c_str());
                if (ImGui::Selectable(e.name.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    open = false;
                    ctx_.confirmDiscard("opening another project", [dir = e.dir](EditorContext& x) {
                        if (const auto why = x.openProject(dir); !why.empty()) x.notify.error(why);
                    });
                }
                ImGui::SetItemTooltip("Double-click to open %s", e.dir.c_str());
                ImGui::TextDisabled("%s", e.dir.c_str());
                if (!e.detail.empty()) ImGui::TextDisabled("%s", e.detail.c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        using D = EditorContext::ProjectDialog;
        const auto dialog = [&](D d, const char* what) {
            open = false;
            ctx_.confirmDiscard(what, [d](EditorContext& x) { x.projectDialog = d; });
        };
        if (ImGui::Button("New Project...")) dialog(D::New, "creating a project");
        ImGui::SameLine();
        if (ImGui::Button("Open Project...")) dialog(D::Open, "opening another project");
        ImGui::SameLine();
        if (ImGui::Button("Continue Without Project")) open = false;
        bool show = ctx_.prefs.get("/startScreen", true);
        if (ImGui::Checkbox("Show at startup", &show)) ctx_.prefs.set("/startScreen", show);
        ImGui::SetItemTooltip("Off: ou-editor starts straight in the game data's levels (File > Start Screen shows this again).");
    }
    ImGui::End();
    if (!open) ctx_.startScreen = false;
}

} // namespace ou::editor
