// Game Window: the standalone game started from the editor (GameWindow.hpp): its state, the command line, the log's tail,
// Play / Stop / Focus, and where its saves go.
#include <imgui.h>
#include <imgui_stdlib.h>

#include "editor/GameWindow.hpp"

namespace ou::editor {
namespace {

class GameWindowPanel final : public Panel {
public:
    GameWindowPanel() : Panel("Game Window", Slot::Floating) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        const GameWindow& g = gameWindow(ctx);
        auto& c = ctx.commands;
        c.button("play.game", ctx), ImGui::SameLine();
        c.button("play.game-from-selection", ctx, "From Selection"), ImGui::SameLine();
        c.button("play.game-from-camera", ctx, "From Here"), ImGui::SameLine();
        c.button("play.game-stop", ctx), ImGui::SameLine();
        c.button("play.game-focus", ctx);
        ImGui::Text("Game: %s", g.status().c_str());
        if (g.state != GameWindow::State::None) {
            ImGui::TextDisabled("level %s", g.unit.c_str());
            ImGui::TextDisabled("saves: %s", g.saves.empty() ? "your own" : g.saves.c_str());
            ImGui::TextDisabled("log: %s", g.log.string().c_str());
        }
        ImGui::SeparatorText("Launch options");
        std::string args = launchOptions(ctx);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputTextWithHint("##args", "extra ou-game arguments, e.g. --no-audio --width 1920 --height 1080", &args)) setLaunchOptions(ctx, args);
        ImGui::SeparatorText("Saves");
        int f = int(saveFolder(ctx));
        bool changed = ImGui::RadioButton("Project (kept in the project's .cache)", &f, int(SaveFolder::Project));
        changed |= ImGui::RadioButton("Fresh each time", &f, int(SaveFolder::Fresh));
        changed |= ImGui::RadioButton("My own saves", &f, int(SaveFolder::Real));
        if (changed) setSaveFolder(ctx, SaveFolder(f));
        ImGui::TextDisabled("Takes effect at the next start. The game never writes to the game folder.");
        if (g.state != GameWindow::State::None) {
            ImGui::SeparatorText("Log");
            ImGui::BeginChild("##log", {0, 0}, ImGuiChildFlags_Borders);
            for (const auto& l : g.logTail(60)) ImGui::TextUnformatted(l.c_str());
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) ImGui::SetScrollHereY(1.0f);
            ImGui::EndChild();
        }
        ImGui::End();
    }
};

} // namespace
OU_EDITOR_PANEL(GameWindowPanel, 3300);
} // namespace ou::editor
