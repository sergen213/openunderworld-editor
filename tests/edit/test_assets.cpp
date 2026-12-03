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

// ---- mesh inspection --------------------------------------------------------------------------------------------------
#include "edit/MeshInspection.hpp"
#include <cmath>
#include "formats/Formats.hpp"

namespace {
scene::Vertex vtx(float x, float y, float z) {
    scene::Vertex v{};
    v.position[0] = x, v.position[1] = y, v.position[2] = z;
    v.normal[2] = 1;
    return v;
}
} // namespace

TEST(Inspection, ValidationFindsEachProblem) {
    scene::MeshData m;
    m.vertices = {vtx(0, 0, 0), vtx(1, 0, 0), vtx(0, 1, 0), vtx(2, 2, 2), vtx(5, 5, 5), vtx(0, 0, 0)};
    m.vertices[3].normal[2] = 0;                       // zero normal
    m.vertices[4].position[0] = std::nanf("");          // NaN, also unused
    m.indices = {0, 1, 2, 0, 0, 1, 0, 1, 5, 0, 1, 9, 3}; // ok, repeated index, zero area (5 = 0), bad index, a tail
    m.submeshes.push_back({.firstIndex = 9, .indexCount = 6});
    const auto g = edit::validateGeometry(m);
    EXPECT_EQ(g.degenerate, 2u);
    EXPECT_EQ(g.badIndices, 1u);
    EXPECT_EQ(g.nonFinite, 1u);
    EXPECT_EQ(g.badNormals, 1u);
    EXPECT_EQ(g.unused, 2u); // 3 and 4 (index 3 is only in the ignored tail)
    EXPECT_EQ(g.partialTriangle, 1u);
    EXPECT_EQ(g.badSubmeshes, 1u);
    EXPECT_FALSE(g.examples.empty());
    const auto s = edit::meshStats(m);
    EXPECT_EQ(s.triangles, 4u);
    EXPECT_EQ(s.max, glm::vec3(2, 2, 2)); // the NaN vertex is left out of the bounds
    const auto r = edit::attributeRanges(m);
    EXPECT_STREQ(r[1].name, "normal");
    EXPECT_TRUE(r[1].present);
    EXPECT_FALSE(r[2].present); // no tangents
}

TEST(Inspection, BindPositionsAndTree) {
    scene::Skeleton s;
    s.bones = {{-1, {0, 0, 10}}, {0, {1, 0, 0}}, {1, {0, 2, 0}}, {0, {-1, 0, 0}}};
    const auto p = edit::bindPositions(s);
    EXPECT_EQ(p[2], glm::vec3(1, 2, 10));
    EXPECT_EQ(p[3], glm::vec3(-1, 0, 10));
    const auto t = edit::boneTree(s);
    EXPECT_EQ(t.roots, std::vector<uint32_t>{0});
    EXPECT_EQ(t.children[0], (std::vector<uint32_t>{1, 3}));
}

TEST(InspectionReal, LaraIsSkinnedWithASkeleton) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const auto sc = formats::loadDrmScene(bf, "pc-w\\lara.drm");
    ASSERT_FALSE(sc.meshes.empty());
    ASSERT_FALSE(sc.skeletons.empty());
    EXPECT_GT(sc.skeletons[0].bones.size(), 20u);
    size_t skinned = 0, triangles = 0;
    edit::GeometryIssues all;
    for (const auto& m : sc.meshes) {
        const auto s = edit::meshStats(m);
        skinned += s.skinned, triangles += s.triangles;
        if (s.skinned) EXPECT_GE(s.skeleton, 0);
        all.add(edit::validateGeometry(m));
    }
    EXPECT_GT(skinned, 0u);
    EXPECT_GT(triangles, 1000u);
    EXPECT_EQ(all.badIndices + all.badSubmeshes + all.nonFinite, 0u); // the decoder's output is well formed
}
