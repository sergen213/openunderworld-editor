// Project management in ou_edit: format 2's details and the 1 -> 2 migration, Save As, unused imported meshes.
#include "edit/Import.hpp"
#include "edit/Project.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>

using namespace ou;
using namespace ou::edit;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / ("ou-manage-test-" + std::to_string(::getpid()) + "-" + name)) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { fs::remove_all(path); }
};

json readJson(const fs::path& p) {
    std::ifstream f(p);
    return json::parse(f);
}

} // namespace

TEST(ProjectManage, Version1MigratesToDetailsAndKeepsData) {
    TempDir t("v1");
    std::ofstream(t.path / "project.json")
        << R"({"schema": "ou-editor-project", "version": 1, "name": "Old", "gameDir": "/g", "settings": {"startLevel": "u1", "grid": 5}})";
    const auto info = Project::info(t.path);
    EXPECT_EQ(info.version, 1);
    EXPECT_EQ(info.name, "Old");
    EXPECT_EQ(info.description, "");
    Project p = Project::open(t.path);
    EXPECT_EQ(p.openedVersion(), 1);
    EXPECT_EQ(p.details(), Project::Details{});
    EXPECT_EQ(p.settings()["startLevel"], "u1");
    p.details() = {"A level pack", "Me", "line one\nline two"};
    p.setName("New");
    p.save();
    const json j = readJson(t.path / "project.json");
    EXPECT_EQ(j["version"], Project::kVersion);
    EXPECT_EQ(j["settings"]["grid"], 5);
    const Project q = Project::open(t.path);
    EXPECT_EQ(q.openedVersion(), Project::kVersion);
    EXPECT_EQ(q.name(), "New");
    EXPECT_EQ(q.details(), (Project::Details{"A level pack", "Me", "line one\nline two"}));
    EXPECT_EQ(q.gameDir(), "/g");
}

TEST(ProjectManage, SaveAsWritesTheEditsToTheNewDirectoryOnly) {
    TempDir t("saveas");
    const fs::path game = t.path / "game", a = t.path / "a", b = t.path / "b";
    fs::create_directories(game);
    Project p = Project::create(a, "A", game);
    p.document("u1").set("editor", "note", {{"label", "kept"}});
    fs::create_directories(a / "screenshots");
    std::ofstream(a / "screenshots" / "shot.ppm") << "P6";

    EXPECT_THROW(p.saveAs(game / "x", game), ProjectError) << "never inside the game directory";
    EXPECT_THROW(p.saveAs(a / "sub", game), ProjectError) << "never inside the project";
    EXPECT_THROW(p.saveAs(a, game), ProjectError) << "a directory that holds a project already";
    EXPECT_EQ(p.dir(), fs::absolute(a));

    p.saveAs(b, game);
    EXPECT_EQ(p.dir(), fs::absolute(b));
    EXPECT_TRUE(fs::exists(b / "levels" / "u1.json"));
    EXPECT_TRUE(fs::exists(b / "screenshots" / "shot.ppm"));
    EXPECT_FALSE(fs::exists(a / "levels" / "u1.json")) << "the original stays as it was last saved";
    const Project q = Project::open(b);
    ASSERT_TRUE(q.find("u1"));
    EXPECT_EQ(q.find("u1")->records(), 1u);
}

TEST(ProjectManage, UnusedModelsAndTheirRemoval) {
    TempDir t("unused");
    const fs::path game = t.path / "game", src = t.path / "src";
    fs::create_directories(game), fs::create_directories(src);
    std::ofstream(src / "tri.obj") << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    Project p = Project::create(t.path / "proj", "P", game);
    AssetRegistry r = AssetRegistry::load(p.dir());
    const auto s = importModel(r, src / "tri.obj");
    EXPECT_EQ(unusedModels(r, p), std::vector<std::string>{s.key});

    p.document("u1").set("meshes", "1", {{"uid", 1}, {"asset", s.file}});
    EXPECT_TRUE(unusedModels(r, p).empty()) << "an unsaved placement counts";
    p.document("u1").set("meshes", "1", nullptr);
    ASSERT_EQ(unusedModels(r, p).size(), 1u);

    fs::create_directories(p.dir() / "variants");
    std::ofstream(p.dir() / "variants" / "v.ou-level.json")
        << json{{"schema", "ou-level"}, {"unit", "u1"}, {"document", {{"meshes", {{"1", {{"uid", 1}, {"asset", s.file}}}}}}}}.dump();
    EXPECT_TRUE(unusedModels(r, p).empty()) << "a saved variant's placement counts";
    std::ofstream(p.dir() / "variants" / "bad.ou-level.json") << "{";
    EXPECT_TRUE(unusedModels(r, p).empty()) << "an unreadable variant keeps every mesh";
    fs::remove_all(p.dir() / "variants");
    ASSERT_EQ(unusedModels(r, p).size(), 1u);

    const auto deps = r.entries.at(s.key).dependencies;
    removeEntry(r, s.key);
    EXPECT_FALSE(fs::exists(p.dir() / s.file));
    for (const auto& d : deps) EXPECT_FALSE(fs::exists(p.dir() / d)) << d;
    EXPECT_FALSE(AssetRegistry::load(p.dir()).entries.contains(s.key));
    EXPECT_THROW(removeEntry(r, s.key), std::runtime_error);
}
