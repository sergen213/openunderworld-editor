// ou-editor: ou-game's host loop (app::gameMain) with the editor's hooks. Takes every ou-game flag, plus
// --editor-test FILE.json or its alias --self-test FILE.json (EditorTest.hpp; here --self-test is the editor scenario, not
// ou-game's gameplay one, which needs a ticking World), --project DIR, --layout PRESET, --theme ID, --list-layouts,
// --list-themes. Without --level / --chapter / --load / --cine it opens the project's start level, else chapter 0's unit.
// Without --game-dir the game directory comes from --config, else the launcher's config (Preferences::gameConfigPath,
// then passed as --config), else the game's own config.json (its game directory only: that file is never written).
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "agent/Proxy.hpp"
#include "app/game/EditorHooks.hpp"
#include "config/Config.hpp"
#include "edit/Project.hpp"
#include "editor/Agent.hpp"
#include "editor/EditorApp.hpp"
#include "editor/Layouts.hpp"
#include "editor/Preferences.hpp"
#include "editor/Themes.hpp"
#include "game/Progress.hpp"

namespace {

std::string configuredGameDir(const std::filesystem::path& config) {
    std::error_code ec;
    if (!std::filesystem::exists(config, ec)) return {};
    try {
        return ou::config::load(config).gameDir;
    } catch (const std::exception&) { // malformed: ou-game reports it when it is the --config
        return {};
    }
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> args{argv[0]};
    std::optional<std::string> testFile, layout, theme, config;
    std::filesystem::path gameDir;
    bool entry = false, help = false;
    std::optional<ou::game::Spawn> spawn; // --spawn X,Y,Z,YAWDEG (ou-game parses it too)
    std::optional<std::filesystem::path> startProject;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--agent-bridge-stdio") return ou::agent::runStdioProxy(); // an agent CLI's MCP server command (docs/agent.md): no window, no game
        if ((a == "--editor-test" || a == "--self-test") && i + 1 < argc) {
            testFile = argv[++i];
            continue;
        }
        if (a == "--project" && i + 1 < argc) { // the editor opens it (ou-game --project plays it standalone)
            startProject = std::filesystem::absolute(argv[++i]);
            continue;
        }
        if (a == "--layout" && i + 1 < argc) {
            layout = argv[++i];
            if (std::ranges::none_of(ou::editor::layoutPresets(), [&](const auto& p) { return *layout == p.id; })) {
                std::fprintf(stderr, "ou-editor: --layout: no preset %s (--list-layouts)\n", layout->c_str());
                return 2;
            }
            continue;
        }
        if (a == "--theme" && i + 1 < argc) {
            theme = argv[++i];
            if (!ou::editor::parseTheme(*theme)) {
                std::fprintf(stderr, "ou-editor: --theme: no theme %s (--list-themes)\n", theme->c_str());
                return 2;
            }
            continue;
        }
        if (a == "--version") {
            std::printf("ou-editor %s\n", OU_EDITOR_VERSION);
            return 0;
        }
        if (a == "--list-commands") { // docs/shortcuts.md: every registered command, its shortcut and what it does
            const ou::editor::EditorApp app(nullptr, std::nullopt, {});
            std::fputs(ou::editor::commandsMarkdown(app.commands()).c_str(), stdout);
            return 0;
        }
        if (a == "--agent-reference") { // docs/agent-reference.md
            std::fputs(ou::editor::agentReference().c_str(), stdout);
            return 0;
        }
        if (a == "--list-layouts" || a == "--list-themes") { // "id<TAB>name" lines (the launcher's choices)
            if (a == "--list-layouts")
                for (const auto& p : ou::editor::layoutPresets()) std::printf("%s\t%s\n", p.id, p.name);
            else
                for (const auto& t : ou::editor::themes()) std::printf("%s\t%s\n", t.id, t.name);
            return 0;
        }
        if (a == "--game-dir" && i + 1 < argc) gameDir = std::filesystem::absolute(argv[i + 1]);
        if (a == "--config" && i + 1 < argc) config = argv[i + 1];
        if (float s[4]; a == "--spawn" && i + 1 < argc && std::sscanf(argv[i + 1], "%f,%f,%f,%f", &s[0], &s[1], &s[2], &s[3]) == 4)
            spawn = ou::game::Spawn{{s[0], s[1], s[2]}, glm::radians(s[3])}; // as ou-game converts it: the same bits
        if (a == "--editor") continue; // ou-game --editor forwards it stripped; harmless if repeated
        help = help || a == "--help" || a == "-h";
        entry = entry || a == "--level" || a == "--chapter" || a == "--load" || a == "--cine";
        args.emplace_back(a);
    }
    std::optional<ou::editor::EditorTest> test;
    if (testFile) {
        try {
            test = ou::editor::EditorTest::load(*testFile);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "ou-editor: editor test %s: %s\n", testFile->c_str(), e.what());
            return 2;
        }
    }
    if (gameDir.empty() && !help) {
        const auto ours = ou::editor::Preferences::gameConfigPath();
        if (config) gameDir = configuredGameDir(*config);
        else if (std::filesystem::exists(ours)) {
            args.push_back("--config"), args.push_back(ours.string()); // the launcher's renderer, window and graphics too
            gameDir = configuredGameDir(ours);
        }
        if (gameDir.empty()) gameDir = configuredGameDir(ou::config::defaultConfigPath());
        if (gameDir.empty()) {
            std::fprintf(stderr, "ou-editor: no game directory. Set it in the editor launcher (ou-editor-launcher, Game page), "
                                 "or pass --game-dir DIR (the Tomb Raider: Underworld install holding tru.exe and bigfile.000).\n");
            return 2;
        }
        args.push_back("--game-dir"), args.push_back(gameDir.string());
    }
    if (!entry) {
        std::string unit(ou::game::kChapters[0].unit);
        if (startProject) try { // the project's start level (an unreadable project: openProject reports it at start)
                if (const auto s = ou::edit::Project::info(*startProject).settings.value("startLevel", std::string()); !s.empty()) unit = s;
            } catch (const std::exception&) {
            }
        args.push_back("--level"), args.push_back("pc-w\\" + unit + ".drm");
    }

    ou::editor::LogCapture log;
    const bool captured = log.start();
    int code = 0;
    {
        ou::editor::EditorApp app(captured ? &log : nullptr, std::move(test), gameDir);
        app.setStartSpawn(spawn);
        if (startProject) app.setStartProject(*startProject);
        if (layout) app.setStartLayout(*layout);
        if (theme) app.setStartTheme(*theme);
        std::vector<char*> cargs;
        for (auto& s : args) cargs.push_back(s.data());
        code = ou::app::gameMain(int(cargs.size()), cargs.data(), &app);
        if (code == 0 && app.testResult()) code = *app.testResult(); // 77 / 1 / 2 from the engine stay as they are
    }
    log.stop();
    return code;
}
