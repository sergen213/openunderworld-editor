// The project dialogs (New / Open, with path validation) and the modal prompt (unsaved changes, recovery, names).
#include <filesystem>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/EditorApp.hpp"
#include "editor/Themes.hpp"

namespace ou::editor {
namespace {

namespace fs = std::filesystem;

// The same test Project::create makes: `dir` at or below `root` (both absolute, symlinks and `..` resolved).
bool inside(const fs::path& dir, const fs::path& root) {
    if (root.empty()) return false;
    const auto rel = fs::weakly_canonical(fs::absolute(dir)).lexically_relative(fs::weakly_canonical(fs::absolute(root)));
    return !rel.empty() && *rel.begin() != "..";
}

// Why `dir` cannot hold a new project ("" = it can).
std::string newProjectProblem(const std::string& dir, const fs::path& gameDir) {
    if (gameDir.empty()) return "The game directory is unknown: start the editor with --game-dir.";
    if (dir.empty()) return "Type the project's directory (it is made when missing).";
    if (!fs::path(dir).is_absolute()) return "Use an absolute path.";
    std::error_code ec;
    if (inside(dir, gameDir)) return "A project may not live inside the game directory (" + gameDir.string() + ").";
    if (fs::exists(fs::path(dir) / "project.json", ec)) return "This directory already holds a project: use Open Project.";
    if (fs::exists(dir, ec) && !fs::is_directory(dir, ec)) return "This path is a file.";
    return "";
}

std::string openProjectProblem(const std::string& dir) {
    if (dir.empty()) return "Type the project's directory.";
    std::error_code ec;
    if (!fs::exists(fs::path(dir) / "project.json", ec)) return "No project.json in this directory.";
    return "";
}

} // namespace

void EditorApp::drawProjectUi() {
    using D = EditorContext::ProjectDialog;
    if (ctx_.projectDialog != D::None) {
        const bool creating = ctx_.projectDialog == D::New;
        const char* title = creating ? "New Project" : "Open Project";
        if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title), dialogError_.clear();
        ImGui::SetNextWindowSize({620, 0}, ImGuiCond_Appearing);
        bool open = true;
        if (ImGui::BeginPopupModal(title, &open)) {
            ImGui::TextWrapped(creating ? "A project is a directory of level override documents; the game data is never written."
                                        : "Open a project directory (it holds project.json).");
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::InputTextWithHint("##dir", "/absolute/path/to/project", &dialogDir_);
            if (creating) ImGui::SetNextItemWidth(-FLT_MIN), ImGui::InputTextWithHint("##name", "Name (default: the directory's name)", &dialogName_);
            if (!creating) {
                const auto recent = ctx_.recentProjects();
                if (!recent.empty()) ImGui::SeparatorText("Recent");
                for (const auto& r : recent)
                    if (ImGui::Selectable(r.c_str(), r == dialogDir_)) dialogDir_ = r;
            }
            const std::string problem = creating ? newProjectProblem(dialogDir_, ctx_.gameDir) : openProjectProblem(dialogDir_);
            if (!problem.empty()) ImGui::TextColored(themeColour(Tone::Warning), "%s", problem.c_str());
            if (!dialogError_.empty()) ImGui::TextColored(themeColour(Tone::Error), "%s", dialogError_.c_str());
            ImGui::BeginDisabled(!problem.empty());
            if (ImGui::Button(creating ? "Create" : "Open")) {
                dialogError_ = creating ? ctx_.newProject(dialogDir_, dialogName_) : ctx_.openProject(dialogDir_);
                if (dialogError_.empty()) ImGui::CloseCurrentPopup(), ctx_.projectDialog = D::None;
            }
            if (!problem.empty()) ImGui::SetItemTooltip("%s", problem.c_str());
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup(), ctx_.projectDialog = D::None;
            ImGui::EndPopup();
        }
        if (!open) ctx_.projectDialog = D::None;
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

} // namespace ou::editor
