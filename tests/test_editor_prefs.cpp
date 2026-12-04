// Preferences: the recent-project list is shared by ou-editor and ou-editor-launcher; a save merges this instance's
// touches and forgets into the list on disk instead of overwriting the other program's changes.
#include "editor/Preferences.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <cstdlib>
#include <optional>
#include <filesystem>

using namespace ou::editor;
namespace fs = std::filesystem;

namespace {

// XDG_CONFIG_HOME pointed at a fresh absolute scratch directory for the test, restored afterwards.
struct ScratchConfig {
    fs::path dir = fs::temp_directory_path() / ("ou-prefs-test-" + std::to_string(::getpid()));
    std::optional<std::string> old;
    ScratchConfig() {
        if (const char* v = std::getenv("XDG_CONFIG_HOME")) old = v;
        fs::remove_all(dir);
        fs::create_directories(dir);
        ::setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
    }
    ~ScratchConfig() {
        old ? ::setenv("XDG_CONFIG_HOME", old->c_str(), 1) : ::unsetenv("XDG_CONFIG_HOME");
        fs::remove_all(dir);
    }
};

std::vector<std::string> onDisk() {
    Preferences p;
    p.load();
    return p.recent(Preferences::kRecentProjects);
}

} // namespace

TEST(EditorPrefs, RecentProjectsMergeAcrossInstances) {
    ScratchConfig scratch;
    Preferences editor, launcher;
    editor.load();
    editor.touchProject("/p/a");
    editor.save();

    launcher.load(); // sees a
    editor.touchProject("/p/b"); // the editor opens b (not saved yet)
    launcher.touchProject("/p/c");
    launcher.forgetProject("/p/a");
    launcher.save(); // c, without a
    EXPECT_EQ(onDisk(), (std::vector<std::string>{"/p/c"}));

    editor.set("/cameraSpeed", 3); // an editor-only key in the same save
    editor.save(); // its b goes on top of the launcher's list; a stays forgotten
    EXPECT_EQ(onDisk(), (std::vector<std::string>{"/p/b", "/p/c"}));
    EXPECT_EQ(editor.recent(Preferences::kRecentProjects), onDisk()) << "the saving instance holds the merged list";
    EXPECT_GT(editor.projectOpened("/p/b"), 0);
    EXPECT_EQ(editor.projectOpened("/p/a"), 0);

    editor.save(); // nothing new: a later save never brings back what the other one removed
    launcher.load();
    launcher.forgetProject("/p/c");
    launcher.save();
    editor.save();
    EXPECT_EQ(onDisk(), (std::vector<std::string>{"/p/b"}));
    Preferences fresh;
    fresh.load();
    EXPECT_EQ(fresh.get("/cameraSpeed", 0), 3);
}
