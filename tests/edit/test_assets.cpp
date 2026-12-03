// edit::AssetCatalog: the real install's inventory (skipped without OU_GAME_DIR) and project file operations.
#include "edit/AssetCatalog.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace ou;
using namespace ou::edit;
namespace fs = std::filesystem;

namespace {
const char* gameDir() { return std::getenv("OU_GAME_DIR"); }

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / ("ou-assets-test-" + std::to_string(::getpid()) + "-" + name)) {
        fs::remove_all(path), fs::create_directories(path);
    }
    ~TempDir() { fs::remove_all(path); }
};

void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
} // namespace

TEST(AssetsReal, InventoryNamesKindsDependenciesSections) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    AssetCatalog c;
    c.build(bf);
    c.waitScan();
    // unitlist.txt declares 86 units; each named one is a Unit in its folder
    EXPECT_GE(c.count(AssetKind::Unit), 80u);
    EXPECT_LE(c.count(AssetKind::Unit), 86u);
    const Asset* puzzle = c.find("pc-w\\l2_puzzleroom.drm");
    ASSERT_TRUE(puzzle);
    EXPECT_EQ(puzzle->kind, AssetKind::Unit);
    EXPECT_EQ(puzzle->folder, "Levels/l2");
    EXPECT_EQ(puzzle->archive, "patch.000"); // CONTAINERS.md §2: the patch's copy wins
    const DrmSummary* s = c.summary(puzzle->id);
    ASSERT_TRUE(s);
    EXPECT_TRUE(s->error.empty()) << s->error;
    EXPECT_TRUE(std::ranges::find(s->dependencies, "g_pda") != s->dependencies.end()); // CONTAINERS.md §4.1
    EXPECT_GT(s->sections.size(), 100u);
    // a dependency of it is named and read; its dependents list the unit
    const Asset* pda = c.find("pc-w\\g_pda.drm");
    ASSERT_TRUE(pda);
    EXPECT_TRUE(c.summary(pda->id));
    const auto users = c.dependents(pda->id);
    EXPECT_TRUE(std::ranges::find(users, puzzle) != users.end());
    // objectlist.txt: id 8 = lara
    const Asset* lara = c.find("pc-w\\lara.drm");
    ASSERT_TRUE(lara);
    EXPECT_EQ(lara->kind, AssetKind::Object);
    EXPECT_EQ(lara->objectId, 8);
    EXPECT_GT(c.summary(lara->id)->counts[size_t(cdc::SectionType::Texture)], 0u);
    // sections are unique by (type, id): 6438 distinct texture ids in the install (CONTAINERS.md §4.3); the scan
    // reaches the DRMs the name sources and dependency lists name, plus unnamed CDRMs by their magic
    EXPECT_GT(c.count(AssetKind::Texture), 5000u);
    EXPECT_LE(c.count(AssetKind::Texture), 6438u);
    EXPECT_GT(c.count(AssetKind::Mesh), 100u);
    const auto tex = c.sectionsOf(lara->id);
    ASSERT_FALSE(tex.empty());
    EXPECT_EQ(tex.front()->parent, size_t(lara - c.assets().data()));
    // unnamed records got a kind from their magic
    size_t unnamed = 0, classified = 0;
    for (const auto& a : c.assets())
        if (a.source == "hash") ++unnamed, classified += !a.magic.empty();
    EXPECT_GT(unnamed, 0u);
    EXPECT_EQ(classified, unnamed);
    EXPECT_FALSE(c.scanning());
}

TEST(Assets, ProjectFilesRenameDeleteWithReferences) {
    TempDir t("project");
    put(t.path / "assets/meshes/crate.obj", "v 0 0 0\n");
    put(t.path / "assets/note.txt", "hello");
    put(t.path / "levels/l2_cliffclimb.json", R"({"uses": "assets/meshes/crate.obj"})");
    put(t.path / ".cache/thumbnails/x.json", "assets/note.txt"); // the cache is no reference
    AssetCatalog c;
    c.setProject(t.path);
    ASSERT_EQ(c.projectFiles().size(), 2u);
    const Asset* crate = c.find("project:assets/meshes/crate.obj");
    ASSERT_TRUE(crate);
    EXPECT_EQ(crate->folder, "Project/assets/meshes");
    EXPECT_EQ(crate->size, 8u);
    EXPECT_FALSE(crate->readOnly);
    EXPECT_EQ(c.references(*crate), std::vector<std::string>{"levels/l2_cliffclimb.json"});
    EXPECT_TRUE(c.references(*c.find("project:assets/note.txt")).empty());

    EXPECT_NE(c.rename("project:assets/meshes/crate.obj", "box.obj"), ""); // referenced
    EXPECT_NE(c.rename("project:assets/note.txt", "../escape.txt"), "");   // path separators
    EXPECT_EQ(c.rename("project:assets/note.txt", "readme.txt"), "");
    EXPECT_TRUE(fs::exists(t.path / "assets/readme.txt"));
    EXPECT_TRUE(c.find("project:assets/readme.txt"));
    EXPECT_FALSE(c.find("project:assets/note.txt"));
    EXPECT_NE(c.remove("project:assets/meshes/crate.obj"), "");
    EXPECT_TRUE(fs::exists(t.path / "assets/meshes/crate.obj"));
    EXPECT_EQ(c.remove("project:assets/meshes/crate.obj", true), "");
    EXPECT_FALSE(fs::exists(t.path / "assets/meshes/crate.obj"));
    EXPECT_EQ(c.projectFiles().size(), 1u);
}
