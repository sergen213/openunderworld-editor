// The agent's file access: confined to the project folder whatever the path says or links to.
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

#include <unistd.h>

#include "agent/ProjectFs.hpp"

using ou::agent::ProjectFs;
namespace fs = std::filesystem;

namespace {
struct Tmp {
    fs::path dir;
    Tmp() {
        dir = fs::temp_directory_path() / ("ou-agent-fs-" + std::to_string(::getpid()));
        fs::remove_all(dir);
        fs::create_directories(dir / "proj" / "assets");
        fs::create_directories(dir / "outside");
        std::ofstream(dir / "outside" / "secret.txt") << "top secret";
        std::ofstream(dir / "proj" / "assets" / "a.txt") << "hello";
    }
    ~Tmp() { fs::remove_all(dir); }
};
} // namespace

TEST(ProjectFs, ReadsAndListsInsideTheProject) {
    Tmp t;
    const ProjectFs f(t.dir / "proj");
    const auto r = f.read("assets/a.txt");
    EXPECT_EQ(r.error, "");
    EXPECT_EQ(r.text, "hello");
    const auto l = f.list("");
    ASSERT_EQ(l.error, "");
    ASSERT_EQ(l.entries.size(), 1u);
    EXPECT_EQ(l.entries[0].name, "assets");
    EXPECT_TRUE(l.entries[0].dir);
}

TEST(ProjectFs, RefusesTraversalAndAbsolutePaths) {
    Tmp t;
    const ProjectFs f(t.dir / "proj");
    for (const char* bad : {"../outside/secret.txt", "assets/../../outside/secret.txt", "/etc/passwd", "a/./b", "assets\\a.txt", "..", "assets/.."}) {
        EXPECT_NE(f.read(bad).error, "") << bad;
        EXPECT_NE(f.write(bad, "x", true), "") << bad;
        EXPECT_NE(f.list(bad).error, "") << bad;
    }
    EXPECT_FALSE(fs::exists(t.dir / "x"));
}

TEST(ProjectFs, NeverFollowsALinkOutOfTheProject) {
    Tmp t;
    fs::create_symlink(t.dir / "outside", t.dir / "proj" / "link");
    fs::create_symlink(t.dir / "outside" / "secret.txt", t.dir / "proj" / "assets" / "file-link.txt");
    const ProjectFs f(t.dir / "proj");
    EXPECT_NE(f.read("link/secret.txt").error, "");
    EXPECT_NE(f.read("assets/file-link.txt").error, "");
    EXPECT_NE(f.write("link/new.txt", "x", true), "");
    EXPECT_NE(f.write("assets/file-link.txt", "overwritten", true), "");
    EXPECT_FALSE(fs::exists(t.dir / "outside" / "new.txt"));
    std::ifstream in(t.dir / "outside" / "secret.txt");
    std::string s((std::istreambuf_iterator<char>(in)), {});
    EXPECT_EQ(s, "top secret");
    for (const auto& e : f.list("").entries) EXPECT_NE(e.name, "link"); // links are not even listed
    fs::path p;
    EXPECT_NE(f.checkedPath("link/secret.txt", p), "");
}

TEST(ProjectFs, WritesNewFilesAndOnlyOverwritesWhenAsked) {
    Tmp t;
    const ProjectFs f(t.dir / "proj");
    EXPECT_EQ(f.write("notes/todo.txt", "one", false), "");
    EXPECT_EQ(f.read("notes/todo.txt").text, "one");
    EXPECT_NE(f.write("notes/todo.txt", "two", false), "");
    EXPECT_EQ(f.write("notes/todo.txt", "two", true), "");
    EXPECT_EQ(f.read("notes/todo.txt").text, "two");
    EXPECT_NE(f.write("big.bin", std::string(ProjectFs::kMaxWrite + 1, 'x'), true), "");
}

TEST(ProjectFs, EditorDocumentsAndSecretsAreOffLimits) {
    Tmp t;
    const ProjectFs f(t.dir / "proj");
    for (const char* p : {"project.json", "levels/l1.json", ".autosave/x", ".cache/y", "assets/a.bak", ".git/config"})
        EXPECT_NE(ProjectFs::writeProtected(p), "") << p;
    EXPECT_EQ(ProjectFs::writeProtected("assets/ok.txt"), "");
    for (const char* p : {".git/config", ".env", "assets/.env.local", "keys/server.pem", "id_rsa", "my-secret.txt", "api_token.json"})
        EXPECT_NE(ProjectFs::readProtected(p), "") << p;
    EXPECT_EQ(ProjectFs::readProtected("assets/a.txt"), "");
    EXPECT_NE(f.write("levels/l1.json", "{}", true), "");
    EXPECT_NE(f.write("project.json", "{}", true), "");
}
