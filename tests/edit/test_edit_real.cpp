// ou_edit on the real game data (skipped without OU_GAME_DIR). Run with absolute scratch XDG_DATA_HOME /
// XDG_CONFIG_HOME: the World reads no save here, but the rule holds for every engine run.
#include "edit/Commands.hpp"
#include "edit/InstanceIndex.hpp"
#include "edit/Picking.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <set>

using namespace ou;
using namespace ou::edit;
namespace fs = std::filesystem;

namespace {
const char* gameDir() { return std::getenv("OU_GAME_DIR"); }

struct ClearOverrides {
    ~ClearOverrides() { formats::clearUnitOverrides(); }
};

std::unique_ptr<game::World> world(const cdc::BigfileSet& bf, const std::string& unit, std::optional<game::Spawn> spawn = {}) {
    auto w = std::make_unique<game::World>(game::UnitLoader([&bf](const std::string& n) { return game::loadUnitData(bf, n); }), unit,
                                           game::loadLaraAnims(bf), spawn);
    w->script().setBigfile(&bf);
    w->enemies().setBigfile(&bf);
    w->tick({}); // the script objects and enemies exist from the first tick
    return w;
}

std::map<uint16_t, std::string> objectNames(const cdc::BigfileSet& bf) {
    const auto list = bf.read("\\tr8\\pc-w\\objectlist.txt");
    return formats::parseObjectList({reinterpret_cast<const char*>(list->data()), list->size()});
}

// Just above the top of uid's first collider (world frame).
std::optional<glm::vec3> aboveCollider(const game::World& w, int32_t uid) {
    for (const auto& d : w.collision().dynamics) {
        if (d.id != uid || !d.shape || d.shape->vertices.empty()) continue;
        glm::vec3 sum(0);
        float top = -1e30f;
        for (const auto& v : d.shape->vertices) {
            const glm::vec3 p(d.transform * glm::vec4(v, 1));
            sum += p, top = std::max(top, p.z);
        }
        const glm::vec3 c = sum / float(d.shape->vertices.size());
        return glm::vec3(c.x, c.y, top + 20);
    }
    return std::nullopt;
}
} // namespace

TEST(EditReal, InstanceIndexCliffclimb) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const ClearOverrides clear;
    formats::clearUnitOverrides();
    auto w = world(bf, "l2_cliffclimb");
    const auto names = objectNames(bf);
    const auto scene = formats::loadLevelScene(bf, "pc-w\\l2_cliffclimb.drm"); // the current unit sits at offset 0
    InstanceIndex index;
    EXPECT_TRUE(index.refresh(*w, names, &scene));
    EXPECT_FALSE(index.refresh(*w, names, &scene)) << "nothing changed";

    std::set<Key> keys;
    for (const auto& it : index.all()) EXPECT_TRUE(keys.insert(it.key).second) << it.key.unit << " " << it.key.local();
    std::map<Category, size_t> perCategory;
    for (const auto& it : index.all()) ++perCategory[it.category];
    std::string summary;
    for (const auto& [c, n] : perCategory) summary += std::string(categoryName(c)) + " " + std::to_string(n) + ", ";
    std::cerr << "l2_cliffclimb + neighbours: " << index.all().size() << " instances: " << summary << "\n";
    for (const Category c : {Category::Prop, Category::Marker, Category::Light, Category::Portal, Category::Trigger, Category::Water})
        EXPECT_GT(index.count(c), 0u) << categoryName(c);

    size_t withMeshes = 0, withBounds = 0, withColliders = 0, dormant = 0, objects = 0;
    for (const auto& it : index.all()) {
        withMeshes += !it.meshes.empty(), withBounds += it.bounds.has_value(), withColliders += it.collider;
        dormant += it.dormant, objects += it.object;
        if (it.key.kind == Kind::Intro && it.key.unit == "l2_cliffclimb") EXPECT_EQ(it.world, it.local) << "offset 0";
    }
    EXPECT_GT(withMeshes, 0u);
    EXPECT_GT(withBounds, 0u);
    EXPECT_GT(withColliders, 0u);
    EXPECT_GT(objects, 0u);
    for (size_t m = 0; m < scene.meshes.size(); ++m)
        if (const auto uid = introUidOfMesh(scene.meshes[m].origin)) {
            EXPECT_EQ(index.keyForMesh(m), index.keyForUid(*uid)) << scene.meshes[m].origin;
            break;
        }
    std::cerr << "dormant " << dormant << ", script objects " << objects << ", colliders " << withColliders << ", meshes " << withMeshes << "\n";
}

// Commands on a live world: a move reaches the script object and its collision (picking finds it there), a delete
// re-enters the unit, undo restores both; the saved project is what the engine's loader reads.
TEST(EditReal, CommandsLiveOnBallcourt) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const ClearOverrides clear;
    formats::clearUnitOverrides();
    const fs::path dir = fs::temp_directory_path() / ("ou-edit-real-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    struct Cleanup {
        fs::path d;
        ~Cleanup() { fs::remove_all(d); }
    } cleanup{dir};
    Project p = Project::create(dir, "Ballcourt", gameDir());
    History h;
    Commands c(p, h, originalUnits(bf));
    auto w = world(bf, "l4_ballcourt", game::Spawn{{-20066, 14150, 3540}, 0});
    int moved = 0, reentered = 0;
    c.hooks.moved = [&](const std::string&, int32_t uid, const glm::mat4&) { moved += uid == 6505; };
    c.hooks.afterReenter = [&] { ++reentered; };
    c.attach(w.get(), &bf);

    InstanceIndex index;
    const auto names = objectNames(bf);
    index.build(*w, names);
    const Key door{"l4_ballcourt", Kind::Intro, 6505};
    ASSERT_TRUE(index.find(door));
    EXPECT_EQ(index.find(door)->category, Category::Door);
    const auto above = aboveCollider(*w, 6505);
    ASSERT_TRUE(above);
    const auto pickAt = [&](glm::vec3 at) {
        index.build(*w, names);
        const auto hit = pick(index, w->collision(), nullptr, Ray{at, {0, 0, -1}}, 2000);
        return hit && hit->key ? std::optional<Key>(*hit->key) : std::nullopt;
    };
    EXPECT_EQ(pickAt(*above), door);

    const glm::vec3 was = w->script().find(6505)->pos;
    Transform tr = *c.transform(door);
    tr.position.x += 3000;
    for (int i = 0; i < 3; ++i) { // a short drag
        Transform step = tr;
        step.position.x -= float(2 - i) * 100;
        ASSERT_TRUE(c.setTransform(std::span(&door, 1), std::span(&step, 1), 1).ok);
    }
    c.endDrag();
    EXPECT_EQ(h.size(), 1u);
    EXPECT_EQ(moved, 3);
    EXPECT_EQ(w->script().find(6505)->pos, was + glm::vec3(3000, 0, 0));
    EXPECT_EQ(pickAt(*above + glm::vec3(3000, 0, 0)), door) << "picked at its new place";
    ASSERT_TRUE(formats::unitOverrides()) << "published at the drag's end";

    c.undo();
    EXPECT_EQ(w->script().find(6505)->pos, was);
    EXPECT_EQ(pickAt(*above), door);

    const auto del = c.remove(std::span(&door, 1));
    ASSERT_TRUE(del.ok);
    EXPECT_EQ(reentered, 1);
    w->tick({});
    EXPECT_FALSE(w->script().find(6505)) << "deleted: the unit re-entered without it";
    c.undo();
    EXPECT_EQ(reentered, 2);
    w->tick({});
    ASSERT_TRUE(w->script().find(6505));
    EXPECT_EQ(w->script().find(6505)->pos, was);

    c.redo(); // deleted again; saved, the engine's own loader reads the project's levels/
    p.save(originalUnits(bf));
    const auto loaded = formats::loadOverrides(dir / "levels");
    ASSERT_TRUE(loaded.contains("l4_ballcourt"));
    EXPECT_TRUE(loaded.at("l4_ballcourt").intros.at(6505).deleted);
}
