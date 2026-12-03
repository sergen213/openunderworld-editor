// ou_edit without game data: batches, arranging, clipboard copy / paste, layers, selection sets, outliner filters.
#include "edit/Arrange.hpp"
#include "edit/Clipboard.hpp"
#include "edit/Commands.hpp"
#include "edit/LevelFiles.hpp"
#include "edit/Organization.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>

using namespace ou;
using namespace ou::edit;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / ("ou-organize-test-" + std::to_string(::getpid()) + "-" + name)) {
        fs::remove_all(path);
    }
    ~TempDir() { fs::remove_all(path); }
};

formats::Intro intro(int32_t uid, uint16_t object, float x) {
    formats::Intro in{};
    in.uniqueId = uid, in.objectId = object, in.position[0] = x;
    std::ranges::fill(in.scale, 1.0f);
    return in;
}

// u1 / u2: 100 (object 3), 101 (object 4, a script: needs its unit), 102 (object 5, at x 30)
OriginalUnits synthetic() {
    return [](const std::string& unit) -> std::optional<formats::Unit> {
        if (unit != "u1" && unit != "u2") return std::nullopt;
        formats::Unit u;
        u.intros = {intro(100, 3, 10), intro(101, 4, 20), intro(102, 5, 30)};
        u.intros[1].scriptId = 9;
        return u;
    };
}

struct Fixture {
    TempDir dir;
    Project p;
    History h;
    Commands c;
    explicit Fixture(const std::string& name) : dir(name), p(Project::create(dir.path, "O", dir.path / "nogame")), c(p, h, synthetic()) {}
};

Instance inst(const std::string& unit, int64_t uid, Category cat, uint32_t scriptId = 0) {
    Instance in;
    in.key = {unit, Kind::Intro, uid}, in.category = cat, in.scriptId = scriptId, in.typeName = "crate";
    return in;
}

} // namespace

TEST(Organize, BatchIsOneUndoStep) {
    Fixture f("batch");
    const Key a{"u1", Kind::Intro, 100}, b{"u1", Kind::Intro, 102};
    f.c.beginBatch();
    ASSERT_TRUE(f.c.setProperty(a, "objectId", 7).ok);
    ASSERT_TRUE(f.c.setProperty(b, "objectId", 7).ok);
    EXPECT_FALSE(f.c.setProperty({"u1", Kind::Intro, 999}, "objectId", 7).ok) << "a refused command";
    EXPECT_EQ(f.h.size(), 0u) << "nothing pushed while batching";
    ASSERT_TRUE(f.c.endBatch("Replace").ok);
    ASSERT_EQ(f.h.size(), 1u);
    EXPECT_EQ(f.h.at(0).label, "Replace");
    EXPECT_EQ(f.c.effectiveUnit("u1")->intros[0].objectId, 7);
    EXPECT_EQ(f.c.effectiveUnit("u1")->intros[2].objectId, 7);
    f.c.undo();
    EXPECT_EQ(f.c.effectiveUnit("u1")->intros[0].objectId, 3);
    EXPECT_EQ(f.c.effectiveUnit("u1")->intros[2].objectId, 5);

    f.c.beginBatch(); // dropped: the documents as before
    ASSERT_TRUE(f.c.setProperty(a, "objectId", 8).ok);
    f.c.endBatch("", false);
    EXPECT_EQ(f.h.position(), 0u);
    EXPECT_EQ(f.c.effectiveUnit("u1")->intros[0].objectId, 3);
}

TEST(Organize, AlignDistributeMirrorRandomise) {
    const std::vector<Transform> ts{{{0, 5, 0}, {0, 0, 0}, glm::vec3(1)}, {{100, 1, 0}, {0, 0, glm::radians(30.f)}, glm::vec3(1)},
                                    {{10, 9, 0}, {0, 0, 0}, {2, 2, 2}}};
    const auto min = align(ts, 1, AlignTo::Min), max = align(ts, 1, AlignTo::Max), mid = align(ts, 1, AlignTo::Centre);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(min[i].position.y, 1);
        EXPECT_EQ(max[i].position.y, 9);
        EXPECT_EQ(mid[i].position.y, 5);
        EXPECT_EQ(mid[i].position.x, ts[i].position.x);
    }
    const auto d = distribute(ts, 0); // order along x kept: 0, 10, 100 -> 0, 50, 100
    EXPECT_EQ(d[0].position.x, 0); EXPECT_EQ(d[2].position.x, 50); EXPECT_EQ(d[1].position.x, 100);
    EXPECT_EQ(distribute(std::span(ts).first(2), 0)[1].position.x, 100) << "fewer than 3: unchanged";

    const auto m = mirror(ts, 0); // centre x 50: 0 -> 100, 100 -> 0; a 30 degree yaw faces -30
    EXPECT_NEAR(m[0].position.x, 100, 1e-4);
    EXPECT_NEAR(m[1].position.x, 0, 1e-4);
    EXPECT_NEAR(m[1].rotation.z, glm::radians(-30.f), 1e-5);
    EXPECT_EQ(m[2].scale, ts[2].scale);
    EXPECT_NEAR(glm::length(glm::vec3(toMatrix(mirror(m, 0)[1])[0]) - glm::vec3(toMatrix(ts[1])[0])), 0, 1e-5) << "twice: the original";

    RandomRanges r;
    r.rotationDeg = {0, 0, 45}, r.scaleMin = 0.5f, r.scaleMax = 2;
    const auto a = randomise(ts, r, 7), b = randomise(ts, r, 7), c = randomise(ts, r, 8);
    for (size_t i = 0; i < ts.size(); ++i) {
        EXPECT_EQ(a[i].rotation, b[i].rotation) << "deterministic per seed";
        EXPECT_EQ(a[i].rotation.x, ts[i].rotation.x) << "a zero range keeps the angle";
        EXPECT_LE(std::abs(a[i].rotation.z - ts[i].rotation.z), glm::radians(45.f) + 1e-5f);
        const float k = a[i].scale.x / ts[i].scale.x;
        EXPECT_GE(k, 0.5f); EXPECT_LE(k, 2.f); EXPECT_FLOAT_EQ(a[i].scale.y / ts[i].scale.y, k) << "uniform";
    }
    EXPECT_NE(a[0].rotation.z, c[0].rotation.z);
}

TEST(Organize, CopyPasteBetweenUnitsAndProjects) {
    Fixture f("clip");
    const std::vector<Key> keys{{"u1", Kind::Intro, 100}, {"u1", Kind::Intro, 101}};
    const auto copied = copyItems(f.c, f.p, keys);
    ASSERT_TRUE(std::holds_alternative<json>(copied)) << std::get<std::string>(copied);
    const std::string text = std::get<json>(copied).dump();
    EXPECT_TRUE(std::holds_alternative<std::string>(copyItems(f.c, f.p, std::vector<Key>{{"u1", Kind::Imf, 0}}))) << "IMFs are not copied";

    // Same unit: both, the scripted one a copy of 101; centre (15, 0, 0) moved to (115, 0, 0); one undo step.
    const auto same = pasteItems(f.c, text, "u1", {115, 0, 0});
    ASSERT_TRUE(same.ok) << same.error;
    ASSERT_EQ(same.created.size(), 2u);
    EXPECT_EQ(f.h.size(), 1u);
    EXPECT_EQ(f.p.find("u1")->get("added", std::to_string(same.created[1].id))["copyOf"], 101);
    EXPECT_FLOAT_EQ(f.c.transform(same.created[0])->position.x, 110);
    EXPECT_FLOAT_EQ(f.c.transform(same.created[1])->position.x, 120);

    // Another unit: the scripted one stays behind (warned), the plain one is a new blank intro.
    const auto other = pasteItems(f.c, text, "u2", {0, 0, 0});
    ASSERT_TRUE(other.ok) << other.error;
    ASSERT_EQ(other.created.size(), 1u);
    EXPECT_EQ(other.warnings.size(), 1u);
    EXPECT_TRUE(f.p.find("u2")->get("added", std::to_string(other.created[0].id))["copyOf"].is_null());
    EXPECT_EQ(f.c.effectiveUnit("u2")->intros.back().objectId, 3);

    // Another project reads the same text.
    Fixture g("clip2");
    const auto into = pasteItems(g.c, text, "u1", {0, 0, 0});
    ASSERT_TRUE(into.ok);
    EXPECT_EQ(into.created.size(), 2u);

    // Invalid text: nothing changes.
    for (const char* bad : {"hello", R"({"schema": "ou-editor-clipboard", "version": 2, "centre": [0,0,0], "items": []})",
                            R"({"schema": "ou-editor-clipboard", "version": 1, "centre": [0,0,0], "items": [{"unit": "u1"}]})"}) {
        const size_t before = g.h.size();
        EXPECT_FALSE(pasteItems(g.c, bad, "u1", {}).ok) << bad;
        EXPECT_EQ(g.h.size(), before);
    }
}

TEST(Organize, LayersLockAndHide) {
    Fixture f("layers");
    const Key a{"u1", Kind::Intro, 100};
    ASSERT_TRUE(f.c.setMeta(std::span(&a, 1), "layer", "Props").ok);
    EXPECT_EQ(layers(f.p.settings(), &f.p).size(), 1u) << "a layer named only by instances is listed";
    setLayer(f.p.settings(), {"Props", true, true});
    EXPECT_TRUE(layerHidden(f.p.settings(), f.c.meta(a)));
    EXPECT_TRUE(f.c.locked(a));
    const Transform t{{1, 2, 3}, {}, glm::vec3(1)};
    EXPECT_FALSE(f.c.setTransform(std::span(&a, 1), std::span(&t, 1)).ok) << "the layer's lock refuses moves";
    setLayer(f.p.settings(), {"Props", false, false});
    EXPECT_TRUE(f.c.setTransform(std::span(&a, 1), std::span(&t, 1)).ok);
    removeLayer(f.p.settings(), "Props");
    EXPECT_FALSE(layerHidden(f.p.settings(), f.c.meta(a)));
}

TEST(Organize, SelectionSetsAndFiltersSaved) {
    Fixture f("sets");
    const std::vector<Key> keys{{"u1", Kind::Intro, 100}, {"u2", Kind::Light, 0}};
    saveSelectionSet(f.p.settings(), "doors", keys);
    Filter flt;
    flt.text = "crate", flt.tag = "boss", flt.modifiedOnly = true, flt.scriptType = "any";
    saveFilter(f.p.settings(), "bosses", flt);
    f.p.save();
    Project back = Project::open(f.dir.path);
    EXPECT_EQ(selectionSet(back.settings(), "doors"), keys);
    EXPECT_EQ(savedFilter(back.settings(), "bosses"), flt);
    EXPECT_FALSE(savedFilter(back.settings(), "none"));
    removeSelectionSet(back.settings(), "doors");
    EXPECT_TRUE(selectionSetNames(back.settings()).empty());
}

TEST(Organize, FilterPasses) {
    Fixture f("filter");
    const Key moved{"u1", Kind::Intro, 100};
    const Transform t{{1, 2, 3}, {}, glm::vec3(1)};
    ASSERT_TRUE(f.c.setTransform(std::span(&moved, 1), std::span(&t, 1)).ok);
    const json meta = {{"layer", "A"}, {"tags", {"boss"}}};
    const Instance a = inst("u1", 100, Category::Door, 9), b = inst("u2", 101, Category::Prop);
    Filter flt;
    EXPECT_TRUE(passes(flt, a, meta, &f.p, "doorbase"));
    flt.categories = 1u << int(Category::Prop);
    EXPECT_FALSE(passes(flt, a, meta, &f.p, "")); EXPECT_TRUE(passes(flt, b, {}, &f.p, ""));
    flt = {}, flt.layer = "A", flt.tag = "boss", flt.unit = "u1";
    EXPECT_TRUE(passes(flt, a, meta, &f.p, "")); EXPECT_FALSE(passes(flt, b, meta, &f.p, ""));
    flt = {}, flt.modifiedOnly = true;
    EXPECT_TRUE(passes(flt, a, {}, &f.p, "")); EXPECT_FALSE(passes(flt, b, {}, &f.p, ""));
    flt = {}, flt.scriptType = "none";
    EXPECT_FALSE(passes(flt, a, {}, &f.p, "")); EXPECT_TRUE(passes(flt, b, {}, &f.p, ""));
    flt.scriptType = "doorbase";
    EXPECT_TRUE(passes(flt, a, {}, &f.p, "doorbase")); EXPECT_FALSE(passes(flt, a, {}, &f.p, "triggervolumebase"));
    flt = {}, flt.text = "DOOR";
    EXPECT_TRUE(passes(flt, a, {}, &f.p, "")) << "category name, any case";
    flt.text = "101";
    EXPECT_TRUE(passes(flt, b, {}, &f.p, "")) << "uid";
}

TEST(LevelFiles, ExportImportAcrossProjectsAndVariants) {
    Fixture f("levelfile");
    const Key moved{"u1", Kind::Intro, 100};
    const Transform t{{5, 6, 7}, {}, glm::vec3(1)};
    ASSERT_TRUE(f.c.setTransform(std::span(&moved, 1), std::span(&t, 1)).ok);
    const auto placed = f.c.place("u1", 3, {{1, 1, 1}, {}, glm::vec3(1)}, std::nullopt, {0, 0, 0, 0});
    ASSERT_TRUE(placed.ok);
    ASSERT_TRUE(f.c.setMeta(std::span(&placed.created[0], 1), "label", "mine").ok);
    const json file = levelFile(f.c, f.p, "u1", "v1");
    EXPECT_EQ(file["schema"], "ou-level");
    ASSERT_EQ(file["resolved"].size(), 4u) << "three retail intros and the added one";
    EXPECT_EQ(file["resolved"][3]["editor"], true);
    EXPECT_EQ(file["resolved"][0]["position"][0], 5.0);

    // Another project whose u2 already uses that editor uid: the import renumbers it (records and metadata follow).
    Fixture g("levelfile2");
    const auto other = g.c.place("u2", 3, {}, std::nullopt, {0, 0, 0, 0});
    ASSERT_EQ(other.created[0].id, placed.created[0].id) << "the same first editor uid";
    const auto r = importLevel(g.c, g.p, file.dump());
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.warnings.size(), 1u);
    EXPECT_EQ(g.h.size(), 2u) << "one undo step";
    const auto u1 = g.c.effectiveUnit("u1");
    EXPECT_EQ(u1->intros[0].position[0], 5.f);
    ASSERT_EQ(u1->intros.size(), 4u);
    const int32_t uid = u1->intros[3].uniqueId;
    EXPECT_NE(uid, other.created[0].id);
    EXPECT_EQ(g.c.meta({"u1", Kind::Intro, uid}).value("label", ""), "mine");
    g.c.undo();
    EXPECT_EQ(g.c.effectiveUnit("u1")->intros.size(), 3u);
    EXPECT_EQ(g.c.effectiveUnit("u1")->intros[0].position[0], 10.f) << "the retail position";

    EXPECT_FALSE(importLevel(g.c, g.p, R"({"schema": "ou-level", "version": 7})").ok);
    EXPECT_FALSE(importLevel(g.c, g.p, "{}").ok);
    json wrong = file;
    wrong["document"]["intros"]["999"] = {{"deleted", true}}; // no such retail intro
    EXPECT_FALSE(importLevel(g.c, g.p, wrong.dump()).ok) << "validated against the unit";
    EXPECT_EQ(g.h.position(), 1u);

    // Variants: files in the project, listed by base unit.
    fs::create_directories(variantPath(f.p, "a").parent_path());
    writeAtomic(variantPath(f.p, "a"), file.dump());
    EXPECT_EQ(variants(f.p), std::vector<std::string>{"a"});
    EXPECT_EQ(variants(f.p, "u2"), std::vector<std::string>{});
    EXPECT_EQ(variantUnit(f.p, "a"), "u1");
}

TEST(LevelFiles, Measure) {
    const std::vector<glm::vec3> p{{0, 0, 0}, {300, 400, 0}, {300, 400, 500}};
    const auto two = measure(std::span(p).first(2));
    EXPECT_FLOAT_EQ(two.distance, 500);
    EXPECT_FLOAT_EQ(two.horizontal, 500);
    EXPECT_FLOAT_EQ(two.height, 0);
    EXPECT_FALSE(two.angleDeg);
    const auto three = measure(p);
    ASSERT_TRUE(three.angleDeg);
    EXPECT_NEAR(*three.angleDeg, 90, 1e-3);
    const std::vector<glm::vec3> up{{0, 0, 0}, {100, 0, 100}};
    EXPECT_NEAR(measure(up).slopeDeg, 45, 1e-4);
    EXPECT_EQ(measure(std::span(p).first(1)).distance, 0);
}
