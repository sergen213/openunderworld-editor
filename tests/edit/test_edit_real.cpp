// ou_edit on the real game data (skipped without OU_GAME_DIR). Run with absolute scratch XDG_DATA_HOME /
// XDG_CONFIG_HOME: the World reads no save here, but the rule holds for every engine run.
#include "edit/Commands.hpp"
#include "edit/InstanceIndex.hpp"
#include "edit/Picking.hpp"
#include "edit/Placement.hpp"
#include "script/Script.hpp"

#include <chrono>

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

std::unique_ptr<game::World> world(const cdc::BigfileSet& bf, const std::string& unit, std::optional<game::Spawn> spawn = {}, bool tick = true) {
    auto w = std::make_unique<game::World>(game::UnitLoader([&bf](const std::string& n) { return game::loadUnitData(bf, n); }), unit,
                                           game::loadLaraAnims(bf), spawn);
    w->script().setBigfile(&bf);
    w->enemies().setBigfile(&bf);
    if (tick) w->tick({}); // the script objects and enemies exist from the first tick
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

// Edit never ticks: the World has no script objects yet. With the script preview (a Runtime given the World's units, as
// EditorContext::scriptView makes it) the categories are those of the ticked World; without, triggers / doors read
// Scripted or Prop.
TEST(EditReal, InstanceCategoriesBeforeFirstTick) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const ClearOverrides clear;
    formats::clearUnitOverrides();
    const auto names = objectNames(bf);
    const game::Spawn spawn{{-20066, 14150, 3540}, 0};
    auto fresh = world(bf, "l4_ballcourt", spawn, false);
    ASSERT_TRUE(fresh->script().objects().empty());
    script::Runtime preview;
    preview.setBigfile(&bf);
    std::vector<script::UnitRef> refs;
    for (const auto& u : fresh->units()) refs.push_back({u.data.name, u.data.drm, u.offset});
    preview.setUnits(refs);
    ASSERT_FALSE(preview.objects().empty());

    InstanceIndex bare, previewed, ticked;
    bare.build(*fresh, names);
    previewed.build(*fresh, names, nullptr, &preview);
    ticked.build(*world(bf, "l4_ballcourt", spawn), names);
    const Key door{"l4_ballcourt", Kind::Intro, 6505};
    ASSERT_TRUE(previewed.find(door));
    EXPECT_EQ(bare.find(door)->category, Category::Scripted) << "the gap the preview closes";
    EXPECT_EQ(bare.count(Category::Trigger), 0u) << "the gap the preview closes";
    EXPECT_EQ(previewed.find(door)->category, Category::Door);
    EXPECT_FALSE(previewed.find(door)->object) << "object stays the World's";
    for (const Category c : {Category::Trigger, Category::Door, Category::Switch, Category::Scripted, Category::Prop}) {
        EXPECT_EQ(previewed.count(c), ticked.count(c)) << categoryName(c);
        std::cerr << categoryName(c) << ": bare " << bare.count(c) << ", preview " << previewed.count(c) << ", ticked " << ticked.count(c) << "\n";
    }
    EXPECT_GT(previewed.count(Category::Trigger), 0u);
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

// The placement palette over every unit: types classified as the engine classifies their intros, with the right way to
// place each in a unit. Then a palette placement of a blank trigger volume with a shape, live after the re-enter, its
// resize, and deletion dropping the shape record (a stale one would make the document invalid).
TEST(EditReal, PlacementPaletteAndTriggerVolume) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const ClearOverrides clear;
    formats::clearUnitOverrides();
    const fs::path cache = fs::temp_directory_path() / ("ou-edit-palette-cache-" + std::to_string(::getpid()) + ".json");
    struct RemoveCache {
        fs::path p;
        ~RemoveCache() { fs::remove(p); }
    } removeCache{cache};
    PlacementCatalog cat;
    const auto t0 = std::chrono::steady_clock::now();
    cat.start(bf, cache);
    cat.wait();
    EXPECT_FALSE(cat.cached());
    {
        PlacementCatalog again; // the next session: read from the cache, the same types
        again.start(bf, cache);
        EXPECT_TRUE(again.cached());
        ASSERT_TRUE(again.ready());
        ASSERT_EQ(again.types().size(), cat.types().size());
        EXPECT_EQ(again.unitInfos(), cat.unitInfos());
        for (size_t i = 0; i < cat.types().size(); ++i) {
            EXPECT_EQ(again.types()[i].units, cat.types()[i].units);
            EXPECT_EQ(again.types()[i].category, cat.types()[i].category);
            EXPECT_EQ(again.types()[i].example, cat.types()[i].example);
        }
    }
    std::printf("palette scan: %zu units, %zu types, %.1f s\n", cat.unitsTotal(), cat.types().size(),
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    EXPECT_GE(cat.unitsTotal(), 80u);
    EXPECT_TRUE(cat.errors().empty()) << cat.errors().front();
    // The level list's metadata (same scan): every installed unit, l4_ballcourt's counts and neighbours.
    EXPECT_GE(cat.unitInfos().size(), 80u);
    const UnitInfo* court = cat.unitInfo("l4_ballcourt");
    ASSERT_TRUE(court);
    EXPECT_GT(court->bytes, 100000u);
    EXPECT_EQ(court->chapter, 4);
    EXPECT_GT(court->intros, 50u);
    EXPECT_GT(court->imfs, 0u);
    EXPECT_GE(court->portals, 1u);
    EXPECT_FALSE(court->neighbours.empty());
    for (const auto& n : court->neighbours) EXPECT_TRUE(cat.unitInfo(n)) << n << ": a neighbour the install has";
    EXPECT_TRUE(cat.unitInfo(cat.unitInfos().front().name));
    const auto byName = [&](const std::string& n) {
        const auto it = std::ranges::find(cat.types(), n, &PlaceType::name);
        return it == cat.types().end() ? nullptr : &*it;
    };
    const PlaceType* volume = byName("triggervolume");
    ASSERT_TRUE(volume);
    EXPECT_EQ(volume->category, Category::Trigger);
    EXPECT_EQ(volume->runtime, "volume");
    EXPECT_GE(volume->units.size(), 40u);
    EXPECT_EQ(placeHow(*volume, "l4_ballcourt").mode, PlaceHow::Mode::Blank);
    const PlaceType* player = byName("player");
    ASSERT_TRUE(player);
    EXPECT_EQ(player->category, Category::PlayerStart);
    EXPECT_EQ(placeHow(*player, "l4_ballcourt").mode, PlaceHow::Mode::None);
    const PlaceType* water = byName("watervolume");
    ASSERT_TRUE(water);
    EXPECT_EQ(placeHow(*water, "l4_pool").mode, PlaceHow::Mode::Copy) << "l4_pool has one: copy it";
    EXPECT_EQ(placeHow(*water, "l4_ballcourt").mode, PlaceHow::Mode::None) << placeHow(*water, "l4_ballcourt").note;
    EXPECT_TRUE(std::ranges::any_of(cat.types(), [](const PlaceType& t) { return t.category == Category::Enemy; }));
    EXPECT_TRUE(std::ranges::any_of(cat.types(), [](const PlaceType& t) { return t.category == Category::Pickup; }));
    EXPECT_TRUE(std::ranges::any_of(cat.types(), [](const PlaceType& t) { return t.category == Category::Door; }));

    const fs::path dir = fs::temp_directory_path() / ("ou-edit-palette-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    struct Cleanup {
        fs::path d;
        ~Cleanup() { fs::remove_all(d); }
    } cleanup{dir};
    Project p = Project::create(dir, "Palette", gameDir());
    History h;
    Commands c(p, h, originalUnits(bf));
    auto w = world(bf, "l4_ballcourt", game::Spawn{{-20066, 14150, 3540}, 0});
    c.attach(w.get(), &bf);
    const glm::vec3 at = w->player().state().pos - w->currentUnit().offset + glm::vec3(600, 0, 0);
    const json shape = {{"type", 1}, {"half", {50, 50, 50}}, {"radius", 0}, {"oneSided", false}};
    const auto r = c.place("l4_ballcourt", volume->objectId, {at, glm::vec3(0), glm::vec3(1)}, std::nullopt, {0, 0, 0, 0}, shape);
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.created.size(), 1u);
    const int32_t uid = int32_t(r.created[0].id);
    EXPECT_EQ(h.size(), 1u) << "one transaction for the intro and its shape";
    w->tick({});
    const script::Object* o = w->script().find(uid);
    ASSERT_TRUE(o) << "a live trigger volume after the re-enter";
    EXPECT_EQ(o->kind, script::Kind::Volume);
    EXPECT_EQ(o->shape.half, glm::vec3(50));
    ASSERT_TRUE(c.setTrigger("l4_ballcourt", uid, nullptr, "half/0", 400).ok);
    w->tick({});
    ASSERT_TRUE(w->script().find(uid));
    EXPECT_EQ(w->script().find(uid)->shape.half.x, 400.f);
    EXPECT_FALSE(c.setTrigger("l4_ballcourt", uid, nullptr, "", nullptr).ok) << "an editor volume has no data shape to reset to";
    const Key k = r.created[0];
    ASSERT_TRUE(c.remove(std::span(&k, 1)).ok);
    EXPECT_TRUE(p.document("l4_ballcourt").get("triggers", std::to_string(uid)).is_null());
    c.undo();
    EXPECT_FALSE(p.document("l4_ballcourt").get("triggers", std::to_string(uid)).is_null());
    p.save(originalUnits(bf));
    const auto loaded = formats::loadOverrides(dir / "levels");
    ASSERT_TRUE(loaded.at("l4_ballcourt").triggers.contains(uid));
    EXPECT_EQ(loaded.at("l4_ballcourt").triggers.at(uid).values.half[0], 400.f);
}
