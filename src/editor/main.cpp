// ou-editor: ou-game's host loop (app::gameMain) with the editor's hooks. Takes every ou-game flag, plus
// --editor-test FILE.json or its alias --self-test FILE.json (EditorTest.hpp; here --self-test is the editor scenario, not
// ou-game's gameplay one, which needs a ticking World). Without --level / --chapter / --load / --cine it opens chapter 0's
// unit.
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/game/EditorHooks.hpp"
#include "editor/EditorApp.hpp"
#include "game/Progress.hpp"

int main(int argc, char** argv) {
    std::vector<std::string> args{argv[0]};
    std::optional<std::string> testFile;
    std::filesystem::path gameDir;
    bool entry = false;
    std::optional<ou::game::Spawn> spawn; // --spawn X,Y,Z,YAWDEG (ou-game parses it too)
    std::optional<std::filesystem::path> startProject;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if ((a == "--editor-test" || a == "--self-test") && i + 1 < argc) {
            testFile = argv[++i];
            continue;
        }
        if (a == "--project" && i + 1 < argc) { // the editor opens it (ou-game --project plays it standalone)
            startProject = std::filesystem::absolute(argv[++i]);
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
        if (a == "--game-dir" && i + 1 < argc) gameDir = std::filesystem::absolute(argv[i + 1]);
        if (float s[4]; a == "--spawn" && i + 1 < argc && std::sscanf(argv[i + 1], "%f,%f,%f,%f", &s[0], &s[1], &s[2], &s[3]) == 4)
            spawn = ou::game::Spawn{{s[0], s[1], s[2]}, glm::radians(s[3])}; // as ou-game converts it: the same bits
        if (a == "--editor") continue; // ou-game --editor forwards it stripped; harmless if repeated
        entry = entry || a == "--level" || a == "--chapter" || a == "--load" || a == "--cine";
        args.emplace_back(a);
    }
    if (!entry) args.push_back("--level"), args.push_back("pc-w\\" + std::string(ou::game::kChapters[0].unit) + ".drm");

    std::optional<ou::editor::EditorTest> test;
    if (testFile) {
        try {
            test = ou::editor::EditorTest::load(*testFile);
        } catch (const std::exception& e) {
            std::fprintf(stderr, "ou-editor: editor test %s: %s\n", testFile->c_str(), e.what());
            return 2;
        }
    }
    ou::editor::LogCapture log;
    const bool captured = log.start();
    int code = 0;
    {
        ou::editor::EditorApp app(captured ? &log : nullptr, std::move(test), gameDir);
        app.setStartSpawn(spawn);
        if (startProject) app.setStartProject(*startProject);
        std::vector<char*> cargs;
        for (auto& s : args) cargs.push_back(s.data());
        code = ou::app::gameMain(int(cargs.size()), cargs.data(), &app);
        if (code == 0 && app.testResult()) code = *app.testResult(); // 77 / 1 / 2 from the engine stay as they are
    }
    log.stop();
    return code;
}
