// ou_edit without game data: documents, projects, history, commands on a synthetic unit, picking.
#include "edit/Commands.hpp"
#include "edit/History.hpp"
#include "edit/Picking.hpp"
#include "edit/Project.hpp"

#include <gtest/gtest.h>
#include <glm/gtc/matrix_transform.hpp>

#include <unistd.h>

#include <filesystem>
#include <fstream>

using namespace ou;
using namespace ou::edit;
namespace fs = std::filesystem;

namespace {

// A scratch directory under the build tree's temp dir, removed afterwards.
struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / ("ou-edit-test-" + std::to_string(::getpid()) + "-" + name)) {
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

formats::Unit syntheticUnit() {
    formats::Unit u;
    u.intros = {intro(100, 3, 1), intro(101, 4, 2), intro(102, 5, 3)};
    u.intros[1].scriptId = 9;
    formats::ImfPlacement imf{};
    for (int i = 0; i < 4; ++i) imf.matrix[5 * i] = 1;
    u.imfs = {imf};
    scene::Light l;
    l.position[0] = 5, l.radius = 300;
    u.environment.lights = {l};
    return u;
}

OriginalUnits synthetic() {
    return [](const std::string& unit) -> std::optional<formats::Unit> {
        if (unit == "u1" || unit == "u2") return syntheticUnit();
        return std::nullopt;
    };
}

const formats::Intro* find(const formats::Unit& u, int64_t uid) {
    const auto it = std::ranges::find(u.intros, int32_t(uid), &formats::Intro::uniqueId);
    return it == u.intros.end() ? nullptr : &*it;
}

std::string read(const fs::path& p) {
    std::ifstream f(p);
    return {std::istreambuf_iterator<char>(f), {}};
}

} // namespace

TEST(Edit, KeyLocalRoundTrip) {
    for (const Key k : {Key{"u", Kind::Intro, 123}, Key{"u", Kind::Imf, 0}, Key{"u", Kind::Light, 7}, Key{"u", Kind::Portal, 2}})
        EXPECT_EQ(Key::parseLocal("u", k.local()), k);
    EXPECT_FALSE(Key::parseLocal("u", "intro:12x"));
    EXPECT_FALSE(Key::parseLocal("u", "thing:1"));
}

TEST(Edit, DocumentRoundTripAndEngineReadsIt) {
    Document d("l4_pool");
    d.set("intros", "100", {{"position", {1, 2, 3}}});
    d.set("added", std::to_string(formats::editorUid(1)),
          {{"uid", formats::editorUid(1)}, {"objectId", 3}, {"position", {0, 0, 0}}, {"rotation", {0, 0, 0}}});
    d.set("editor", "intro:100", {{"label", "front door"}, {"locked", true}});
    const auto back = Document::fromJson(d.toJson());
    EXPECT_EQ(back.toJson(), d.toJson());
    EXPECT_EQ(back.get("editor", "intro:100")["label"], "front door");
    // The file is the engine's own override document (formats::loadOverrides reads the project's levels/).
    const auto [unit, o] = formats::overridesFromJson(d.toJson());
    EXPECT_EQ(unit, "l4_pool");
    ASSERT_TRUE(o.intros.contains(100));
    EXPECT_EQ((*o.intros.at(100).position)[2], 3.f);
    ASSERT_EQ(o.added.size(), 1u);
    EXPECT_THROW(Document::fromJson(R"({"schema":"ou-unit-overrides","version":1,"unit":"u","editorVersion":9})"), ProjectError);
}

TEST(Edit, Migration) {
    json doc = {{"v", 0}, {"old", 1}};
    const Migrations steps{{0, [](json& j) { j["new"] = j["old"]; j.erase("old"); }}};
    migrate(doc, "v", 1, steps);
    EXPECT_EQ(doc["v"], 1);
    EXPECT_EQ(doc["new"], 1);
    EXPECT_FALSE(doc.contains("old"));
    json newer = {{"v", 2}};
    EXPECT_THROW(migrate(newer, "v", 1, steps), ProjectError);
    json gap = {{"v", 0}};
    EXPECT_THROW(migrate(gap, "v", 2, steps), ProjectError) << "no step 1 -> 2";
    // A document of an older editor version is migrated on open.
    Document d("u1");
    d.set("intros", "100", {{"deleted", true}});
    json j = json::parse(d.toJson());
    j["editorVersion"] = 0;
    j["legacy"] = true;
    const auto migrated = Document::fromJson(j.dump(), {{0, [](json& x) { x.erase("legacy"); }}});
    EXPECT_EQ(migrated.get("intros", "100")["deleted"], true);
}

TEST(Edit, ProjectCreateOpenSaveAtomic) {
    TempDir t("project");
    const fs::path game = t.path / "game", dir = t.path / "proj";
    fs::create_directories(game);
    EXPECT_THROW(Project::create(game / "inside", "x", game), ProjectError) << "never inside the game directory";
    Project p = Project::create(dir, "Test", game);
    EXPECT_THROW(Project::create(dir, "again", game), ProjectError);
    for (const char* sub : {"levels", "assets", "generated", ".autosave"}) EXPECT_TRUE(fs::is_directory(dir / sub)) << sub;
    p.settings()["grid"] = 50;
    p.document("u1").set("intros", "100", {{"position", {9, 9, 9}}});
    p.save(synthetic());
    const std::string first = read(dir / "levels" / "u1.json");
    EXPECT_NE(first.find("\"editorVersion\""), std::string::npos);

    // A second save keeps the first as .bak.
    p.document("u1").set("intros", "101", {{"deleted", true}});
    p.save(synthetic());
    EXPECT_EQ(read(dir / "levels" / "u1.json.bak"), first);

    // A crash during a write leaves a stray .tmp: ignored on open, the saved file intact.
    std::ofstream(dir / "levels" / "u1.json.tmp") << "{ half written";
    const Project q = Project::open(dir);
    EXPECT_EQ(q.name(), "Test");
    EXPECT_EQ(q.gameDir(), game);
    ASSERT_TRUE(q.find("u1"));
    EXPECT_EQ(q.find("u1")->get("intros", "101")["deleted"], true);
    EXPECT_EQ(q.documents().size(), 1u);
    EXPECT_TRUE(Project::open(dir).overrides().at("u1").intros.at(100).position.has_value());

    // Validation refuses a document that does not fit its unit; nothing is written.
    p.document("u1").set("intros", "999", {{"deleted", true}});
    p.document("u2").set("imfs", "5", {{"original", std::vector<float>(16, 0)}, {"matrix", std::vector<float>(16, 0)}});
    try {
        p.save(synthetic());
        FAIL() << "saved an invalid project";
    } catch (const ProjectError& e) {
        EXPECT_NE(std::string(e.what()).find("intro 999"), std::string::npos) << e.what();
        EXPECT_NE(std::string(e.what()).find("imf 5"), std::string::npos) << e.what();
    }
    EXPECT_FALSE(fs::exists(dir / "levels" / "u2.json"));
    EXPECT_EQ(read(dir / "levels" / "u1.json"), Project::open(dir).find("u1")->toJson());
}

TEST(Edit, AutosaveRecovery) {
    TempDir t("autosave");
    Project p = Project::create(t.path, "A", t.path / "nogame");
    p.document("u1").set("intros", "100", {{"position", {1, 1, 1}}});
    p.save(synthetic());
    EXPECT_TRUE(p.recoverable().empty());
    p.document("u1").set("intros", "100", {{"position", {2, 2, 2}}});
    p.document("u2").set("intros", "102", {{"deleted", true}});
    p.autosave();
    EXPECT_EQ(p.recoverable(), (std::vector<std::string>{"u1", "u2"})) << "newer than saved, or never saved";
    Project reopened = Project::open(t.path);
    EXPECT_EQ(reopened.find("u1")->get("intros", "100")["position"][0], 1);
    for (const auto& u : reopened.recoverable()) reopened.recover(u);
    EXPECT_EQ(reopened.find("u1")->get("intros", "100")["position"][0], 2);
    EXPECT_EQ(reopened.find("u2")->get("intros", "102")["deleted"], true);
    reopened.save(synthetic());
    EXPECT_TRUE(reopened.recoverable().empty()) << "a save clears the autosaves";
}

// Version 0 fixtures (files from before the editor stamped a version: a hand-made project of engine override documents,
// as ou-game reads a project's levels/) migrate on open, save as the current version, and then round-trip unchanged.
TEST(Edit, MigrationChainVersion0Fixture) {
    TempDir t("migrate-v0");
    fs::create_directories(t.path / "levels");
    std::ofstream(t.path / "project.json") << R"({"schema": "ou-editor-project", "name": "Hand made"})";
    std::ofstream(t.path / "levels" / "u1.json")
        << R"({"schema": "ou-unit-overrides", "version": 1, "unit": "u1", "intros": {"100": {"position": [9, 9, 9]}, "102": {"deleted": true}}})";
    Project p = Project::open(t.path);
    EXPECT_EQ(p.name(), "Hand made");
    EXPECT_TRUE(p.settings().is_object());
    ASSERT_TRUE(p.find("u1"));
    EXPECT_EQ(p.find("u1")->get("intros", "100")["position"][0], 9);
    EXPECT_EQ(p.find("u1")->get("intros", "102")["deleted"], true);
    p.save(synthetic());
    const std::string project = read(t.path / "project.json"), level = read(t.path / "levels" / "u1.json");
    EXPECT_EQ(json::parse(project)["version"], Project::kVersion);
    EXPECT_EQ(json::parse(level)["editorVersion"], Document::kVersion);
    // Round trip: open + save of the migrated files writes the same bytes; the engine still reads the document.
    Project q = Project::open(t.path);
    q.save(synthetic());
    EXPECT_EQ(read(t.path / "project.json"), project);
    EXPECT_EQ(read(t.path / "levels" / "u1.json"), level);
    EXPECT_TRUE(formats::loadOverrides(t.path / "levels").at("u1").intros.at(102).deleted);
}

// A file of a newer editor is refused with a message saying so, and never written over.
TEST(Edit, NewerVersionRefusedAndNeverOverwritten) {
    TempDir t("migrate-newer");
    {
        Project p = Project::create(t.path, "N", t.path / "nogame");
        p.document("u1").set("intros", "100", {{"deleted", true}});
        p.save(synthetic());
    }
    const std::string newerProject = R"({"schema": "ou-editor-project", "version": 99, "name": "Future"})";
    const std::string savedProject = read(t.path / "project.json");
    std::ofstream(t.path / "project.json", std::ios::trunc) << newerProject;
    try {
        (void)Project::open(t.path);
        FAIL() << "opened a newer project";
    } catch (const ProjectError& e) {
        EXPECT_NE(std::string(e.what()).find("written by a newer editor"), std::string::npos) << e.what();
    }
    EXPECT_EQ(read(t.path / "project.json"), newerProject);

    std::ofstream(t.path / "project.json", std::ios::trunc) << savedProject;
    Project p = Project::open(t.path);
    p.document("u1").set("intros", "101", {{"deleted", true}});
    // Another (newer) editor saves the level while this one has it open: this save refuses to overwrite it.
    const std::string newerLevel = R"({"schema": "ou-unit-overrides", "version": 2, "unit": "u1", "editorVersion": 7})";
    std::ofstream(t.path / "levels" / "u1.json", std::ios::trunc) << newerLevel;
    try {
        p.save(synthetic());
        FAIL() << "overwrote a newer level";
    } catch (const ProjectError& e) {
        EXPECT_NE(std::string(e.what()).find("levels/u1.json: written by a newer editor"), std::string::npos) << e.what();
    }
    EXPECT_EQ(read(t.path / "levels" / "u1.json"), newerLevel);
    EXPECT_EQ(read(t.path / "project.json"), savedProject) << "nothing written";
    EXPECT_THROW((void)Project::open(t.path), ProjectError) << "the newer level refuses the open too";
}

// Saves leave no temp files behind and keep the previous file as .bak; preferences-style single files too.
TEST(Edit, WriteAtomicLeavesNoTempAndKeepsBackup) {
    TempDir t("atomic");
    fs::create_directories(t.path);
    const fs::path f = t.path / "editor.json";
    writeAtomic(f, "one\n");
    writeAtomic(f, "two\n");
    EXPECT_EQ(read(f), "two\n");
    EXPECT_EQ(read(t.path / "editor.json.bak"), "one\n");
    EXPECT_FALSE(fs::exists(t.path / "editor.json.tmp"));
    EXPECT_THROW(writeAtomic(t.path / "missing" / "x.json", "x"), ProjectError) << "an unwritable path throws";
}

TEST(Edit, UidAllocation) {
    TempDir t("uids");
    Project p = Project::create(t.path, "U", t.path / "nogame");
    const int32_t a = p.allocateUid();
    EXPECT_TRUE(formats::isEditorUid(a));
    EXPECT_EQ(a, formats::editorUid(1));
    p.document("u1").set("added", std::to_string(formats::editorUid(41)), {{"uid", formats::editorUid(41)}});
    p.document("u2").set("added", std::to_string(formats::editorUid(7)), {{"uid", formats::editorUid(7)}});
    EXPECT_EQ(p.allocateUid(), formats::editorUid(42)) << "project-wide";
}

TEST(Edit, HistoryUndoRedoMergeDirty) {
    History h;
    std::vector<std::string> applied;
    std::vector<History::Event> events;
    h.setApplier([&](const Transaction& t, bool undo) { applied.push_back((undo ? "-" : "+") + t.label); });
    h.subscribe([&](History::Event e, const Transaction*) { events.push_back(e); });
    EXPECT_FALSE(h.dirty());
    h.push({"a", {{"u", "intros", "1", nullptr, 1}}, 0});
    EXPECT_TRUE(h.dirty());
    h.markSaved();
    EXPECT_FALSE(h.dirty());
    // A drag: three pushes with one key fold into one transaction (first before, last after).
    h.push({"drag", {{"u", "intros", "2", nullptr, 1}}, 7});
    h.push({"drag", {{"u", "intros", "2", 1, 2}}, 7});
    h.push({"drag", {{"u", "intros", "2", 2, 3}, {"u", "intros", "3", nullptr, 5}}, 7});
    EXPECT_EQ(h.size(), 2u);
    h.endMerge();
    h.push({"drag", {{"u", "intros", "2", 3, 4}}, 7});
    EXPECT_EQ(h.size(), 3u) << "a new drag after endMerge";
    EXPECT_TRUE(h.undo());
    EXPECT_TRUE(h.undo());
    EXPECT_FALSE(h.dirty()) << "back at the saved state";
    EXPECT_EQ(h.redoLabel(), "drag");
    EXPECT_TRUE(h.redo());
    EXPECT_TRUE(h.dirty());
    EXPECT_EQ(applied, (std::vector<std::string>{"-drag", "-drag", "+drag"}));
    // A new push drops the redo branch.
    h.push({"b", {{"u", "intros", "9", nullptr, 1}}, 0});
    EXPECT_FALSE(h.canRedo());
    EXPECT_EQ(h.size(), 3u);
    // Undo to the start, then a new edit: the saved state (after "a") is gone, the project stays dirty.
    while (h.undo()) {
    }
    h.push({"c", {{"u", "intros", "1", nullptr, 2}}, 0});
    h.undo();
    EXPECT_TRUE(h.dirty());
    EXPECT_NE(std::ranges::find(events, History::Event::Merged), events.end());
    h.clear();
    EXPECT_FALSE(h.canUndo());
    EXPECT_FALSE(h.dirty());
}

TEST(Edit, CommandsTransformUndoRedo) {
    TempDir t("cmd-transform");
    Project p = Project::create(t.path, "C", t.path / "nogame");
    History h;
    Commands c(p, h, synthetic());
    const Key door{"u1", Kind::Intro, 100};
    for (int i = 1; i <= 5; ++i) { // a drag of five steps
        const Transform tr{{float(i * 10), 0, 0}, {0, 0, 0.5f}, glm::vec3(1)};
        ASSERT_TRUE(c.setTransform(std::span(&door, 1), std::span(&tr, 1), 42).ok);
    }
    c.endDrag();
    EXPECT_EQ(h.size(), 1u);
    EXPECT_EQ(c.transform(door)->position.x, 50.f);
    EXPECT_EQ(c.transform(door)->rotation.z, 0.5f);
    EXPECT_FALSE(p.find("u1")->get("intros", "100").contains("scale")) << "unit scale is not written";
    c.undo();
    EXPECT_EQ(c.transform(door)->position.x, 1.f) << "the original";
    EXPECT_TRUE(p.find("u1")->get("intros", "100").is_null());
    c.redo();
    EXPECT_EQ(c.transform(door)->position.x, 50.f);

    // IMF and light placements carry their originals.
    const Key imf{"u1", Kind::Imf, 0}, light{"u1", Kind::Light, 0};
    const Transform moved{{7, 8, 9}, {0, 0.25f, 0}, {2, 2, 2}};
    ASSERT_TRUE(c.setTransform(std::span(&imf, 1), std::span(&moved, 1)).ok);
    const auto imfNow = c.transform(imf);
    EXPECT_NEAR(imfNow->position.z, 9, 1e-5);
    EXPECT_NEAR(imfNow->rotation.y, 0.25f, 1e-5);
    EXPECT_NEAR(imfNow->scale.x, 2, 1e-5);
    ASSERT_TRUE(c.setTransform(std::span(&light, 1), std::span(&moved, 1)).ok);
    EXPECT_EQ(c.transform(light)->position.y, 8.f);
    ASSERT_TRUE(c.setProperty(light, "values/radius", 1234.0).ok);
    EXPECT_EQ(c.effectiveUnit("u1")->environment.lights[0].radius, 1234.f);
    EXPECT_FALSE(c.setProperty(light, "values/radius", "big").ok) << "refused: not a number";
    EXPECT_FALSE(c.setProperty(door, "objectId", 70000).ok) << "refused: not a u16";
    EXPECT_EQ(c.effectiveUnit("u1")->environment.lights[0].radius, 1234.f) << "a refused edit changes nothing";
    ASSERT_TRUE(c.setProperty(door, "objectId", 44).ok);
    EXPECT_EQ(find(*c.effectiveUnit("u1"), 100)->objectId, 44);

    // Locked: transform, property and delete refuse; metadata stays editable.
    ASSERT_TRUE(c.setMeta(std::span(&door, 1), "locked", true).ok);
    const Transform any{};
    EXPECT_FALSE(c.setTransform(std::span(&door, 1), std::span(&any, 1)).ok);
    EXPECT_FALSE(c.remove(std::span(&door, 1)).ok);
    ASSERT_TRUE(c.rename(door, "Front door").ok);
    EXPECT_EQ(c.meta(door)["label"], "Front door");
    EXPECT_FALSE(c.setMeta(std::span(&door, 1), "colour", 1).ok) << "only the documented fields";
    c.undo(), c.undo();
    EXPECT_FALSE(c.locked(door));
}

TEST(Edit, CommandsEnvironmentAndLightExtras) {
    TempDir t("cmd-environment");
    Project p = Project::create(t.path, "C", t.path / "nogame");
    History h;
    Commands c(p, h, synthetic());
    const float fogFar = c.effectiveUnit("u1")->environment.fogFar;
    ASSERT_TRUE(c.setEnvironment("u1", "fogFar", 4321.0).ok);
    ASSERT_TRUE(c.setEnvironment("u1", "sunColor/1", 0.5).ok);
    EXPECT_EQ(c.effectiveUnit("u1")->environment.fogFar, 4321.f);
    EXPECT_EQ(c.effectiveUnit("u1")->environment.sunColor[1], 0.5f);
    EXPECT_FALSE(c.setEnvironment("u1", "fogFar", "far").ok) << "refused: not a number";
    EXPECT_FALSE(c.setEnvironment("u1", "pssmSplits/9", 0.5).ok) << "refused: no such split";
    EXPECT_EQ(c.effectiveUnit("u1")->environment.fogFar, 4321.f) << "a refused edit changes nothing";

    const Key light{"u1", Kind::Light, 0};
    ASSERT_TRUE(c.setProperty(light, "values/fadeRange", 250.0).ok);
    EXPECT_EQ(c.effectiveUnit("u1")->environment.lights[0].fadeRange, 250.f);

    p.save();
    const auto saved = formats::loadOverrides(t.path / "levels"); // what the engine reads
    ASSERT_TRUE(saved.at("u1").environment);
    EXPECT_EQ(saved.at("u1").environment->values.fogFar, 4321.f);
    EXPECT_EQ(saved.at("u1").environment->original.fogFar, fogFar);
    EXPECT_EQ(saved.at("u1").lights.at(0).values.fadeRange, 250.f);

    c.undo(); // the light
    ASSERT_TRUE(c.setEnvironment("u1", "", nullptr).ok);
    EXPECT_EQ(c.effectiveUnit("u1")->environment.fogFar, fogFar);
    EXPECT_TRUE(p.find("u1")->get("environment", "values").is_null());
    c.undo();
    EXPECT_EQ(c.effectiveUnit("u1")->environment.fogFar, 4321.f);
    c.undo(), c.undo();
    EXPECT_EQ(c.effectiveUnit("u1")->environment.fogFar, fogFar);
    EXPECT_TRUE(p.find("u1")->get("environment", "original").is_null());
}

TEST(Edit, CommandsWaterOverride) {
    TempDir t("cmd-water");
    Project p = Project::create(t.path, "C", t.path / "nogame");
    History h;
    Commands c(p, h, [](const std::string& unit) -> std::optional<formats::Unit> {
        if (unit != "u1") return std::nullopt;
        auto u = syntheticUnit();
        u.intros[1].data = cdc::Pointer{1, 0x40}; // intro 101: a watervolume with data
        return u;
    });
    formats::WaterValues w;
    w.halfExtents = {100, 200, 50}, w.waves = true, w.waveScale = 2;
    formats::UnitOverrides doc;
    doc.water[0] = {w, w};
    const json original = json::parse(formats::overridesToJson("u1", doc))["water"]["0"]["values"];

    ASSERT_TRUE(c.setWater("u1", 101, original, "depth", 40.0).ok);
    ASSERT_TRUE(c.setWater("u1", 101, original, "wave/2/3", 1.25).ok);
    EXPECT_FALSE(c.setWater("u1", 101, original, "waves", "yes").ok) << "refused: not a boolean";
    EXPECT_FALSE(c.setWater("u1", 100, original, "depth", 1.0).ok) << "refused: intro 100 has no data";
    EXPECT_EQ(h.size(), 2u);
    p.save();
    const auto saved = formats::loadOverrides(t.path / "levels").at("u1").water.at(101);
    EXPECT_EQ(saved.original, w);
    EXPECT_EQ(saved.values.depth, 40.f);
    EXPECT_EQ(saved.values.wave[2][3], 1.25f);
    ASSERT_TRUE(c.setWater("u1", 101, original, "", nullptr).ok);
    EXPECT_TRUE(p.find("u1")->get("water", "101").is_null());
    c.undo();
    EXPECT_EQ(p.find("u1")->get("water", "101")["values"]["depth"], 40.0);
}

// Terrain group overrides: a document section the engine reads (formats::loadOverrides -> UnitOverrides::terrainGroups),
// undoable, refused for non-booleans and no-op changes, reset by null.
TEST(Edit, CommandsTerrainGroupOverride) {
    TempDir t("cmd-terrain");
    Project p = Project::create(t.path, "C", t.path / "nogame");
    History h;
    Commands c(p, h, synthetic());
    ASSERT_TRUE(c.setTerrainGroup("u1", 3, false).ok);
    ASSERT_TRUE(c.setTerrainGroup("u1", 0, true).ok);
    EXPECT_FALSE(c.setTerrainGroup("u1", 3, false).ok) << "refused: no change";
    EXPECT_FALSE(c.setTerrainGroup("u1", 3, "off").ok) << "refused: not a boolean";
    EXPECT_EQ(h.size(), 2u);
    p.save();
    const auto saved = formats::loadOverrides(t.path / "levels").at("u1").terrainGroups;
    EXPECT_EQ(saved, (std::map<uint32_t, bool>{{0, true}, {3, false}}));
    const auto reopened = Project::open(t.path);
    EXPECT_EQ(reopened.find("u1")->get("terrainGroups", "3"), false);
    ASSERT_TRUE(c.setTerrainGroup("u1", 3, nullptr).ok);
    EXPECT_TRUE(p.find("u1")->get("terrainGroups", "3").is_null());
    c.undo();
    EXPECT_EQ(p.find("u1")->get("terrainGroups", "3"), false);
    c.undo(), c.undo();
    EXPECT_TRUE(p.find("u1")->empty());
}

TEST(Edit, CommandsCreateDeleteDuplicateUndo) {
    TempDir t("cmd-structure");
    Project p = Project::create(t.path, "C", t.path / "nogame");
    History h;
    Commands c(p, h, synthetic());
    const size_t retail = syntheticUnit().intros.size();

    const auto made = c.create("u1", 12, {{1, 2, 3}, {}, glm::vec3(1)});
    ASSERT_TRUE(made.ok);
    ASSERT_EQ(made.created.size(), 1u);
    const Key created = made.created[0];
    EXPECT_TRUE(formats::isEditorUid(int32_t(created.id)));
    EXPECT_EQ(find(*c.effectiveUnit("u1"), created.id)->objectId, 12);

    const Key scripted{"u1", Kind::Intro, 101};
    const auto dup = c.duplicate(std::span(&scripted, 1), {0, 100, 0});
    ASSERT_TRUE(dup.ok);
    const Key copy = dup.created.at(0);
    EXPECT_NE(copy.id, created.id);
    const auto* in = find(*c.effectiveUnit("u1"), copy.id);
    ASSERT_TRUE(in);
    EXPECT_EQ(in->scriptId, 9u) << "a duplicate keeps the source's script (copyOf)";
    EXPECT_EQ(in->position[1], 100.f);
    // Duplicating the copy names the original intro again.
    const auto dup2 = c.duplicate(std::span(&copy, 1));
    ASSERT_TRUE(dup2.ok);
    EXPECT_EQ(p.find("u1")->get("added", std::to_string(dup2.created[0].id))["copyOf"], 101);

    const Key retailKey{"u1", Kind::Intro, 100};
    const Key gone[] = {retailKey, created};
    ASSERT_TRUE(c.remove(gone).ok);
    auto u = c.effectiveUnit("u1");
    EXPECT_FALSE(find(*u, 100)) << "tombstoned";
    EXPECT_FALSE(find(*u, created.id)) << "editor intro removed";
    EXPECT_TRUE(p.find("u1")->get("intros", "100")["deleted"]);
    const Key imf{"u1", Kind::Imf, 0};
    EXPECT_FALSE(c.remove(std::span(&imf, 1)).ok) << "no tombstone for IMFs";
    EXPECT_EQ(c.effectiveUnit("u1")->intros.size(), retail - 1 + 2);

    // Undo everything, then redo everything.
    std::vector<size_t> sizes;
    while (c.undo()) sizes.push_back(c.effectiveUnit("u1")->intros.size());
    EXPECT_EQ(sizes, (std::vector<size_t>{retail + 3, retail + 2, retail + 1, retail}));
    EXPECT_TRUE(p.find("u1")->empty()) << "back to the original data";
    while (c.redo()) {
    }
    u = c.effectiveUnit("u1");
    EXPECT_EQ(u->intros.size(), retail - 1 + 2);
    EXPECT_TRUE(find(*u, dup2.created[0].id));
    // The redone uids are the same ones (the transactions hold the records).
    EXPECT_TRUE(find(*u, copy.id));
}

TEST(Edit, ScreenRay) {
    render::Camera cam;
    cam.position = {10, 20, 30}, cam.yaw = 0.3f, cam.pitch = -0.2f;
    const render::ScreenRect rect{100, 50, 800, 600};
    const auto centre = screenRay(cam, rect, {500, 350});
    ASSERT_TRUE(centre);
    EXPECT_NEAR(glm::distance(centre->dir, cam.forward()), 0, 1e-4f);
    EXPECT_EQ(centre->origin, cam.position);
    const auto right = screenRay(cam, rect, {899, 350});
    ASSERT_TRUE(right);
    EXPECT_GT(glm::dot(right->dir, cam.right()), 0.3f) << "the right edge looks right";
    const auto top = screenRay(cam, rect, {500, 51});
    EXPECT_GT(top->dir.z, centre->dir.z) << "the top edge looks up";
    EXPECT_FALSE(screenRay(cam, rect, {50, 350})) << "outside the viewport";
    EXPECT_FALSE(screenRay(cam, {0, 0, 0, 0}, {0, 0}));
}

TEST(Edit, PickMeshes) {
    scene::SceneData sc;
    const auto quad = [](std::string origin, glm::vec3 at) { // a 200 x 200 quad facing +X, centred on `at`
        scene::MeshData m;
        for (const auto& p : {glm::vec3(0, -100, -100), glm::vec3(0, 100, -100), glm::vec3(0, 100, 100), glm::vec3(0, -100, 100)}) {
            scene::Vertex v{};
            v.position[0] = p.x, v.position[1] = p.y, v.position[2] = p.z;
            m.vertices.push_back(v);
        }
        m.indices = {0, 1, 2, 0, 2, 3};
        m.transform[12] = at.x, m.transform[13] = at.y, m.transform[14] = at.z;
        m.origin = std::move(origin);
        return m;
    };
    sc.meshes = {quad("pc-w\\far.drm @intro 7", {500, 0, 0}), quad("pc-w\\near.drm @intro 5 @section 1", {300, 0, 0}), quad("terrain", {100, 400, 0})};
    const Ray ray{{0, 10, 20}, {1, 0, 0}};
    const auto hit = pickMeshes(sc, ray, 1e6f);
    ASSERT_TRUE(hit);
    EXPECT_EQ(hit->mesh, 1u);
    EXPECT_EQ(hit->uid, 5);
    EXPECT_NEAR(hit->t, 300, 1e-3f);
    EXPECT_NEAR(hit->point.y, 10, 1e-3f);
    EXPECT_NEAR(hit->normal.x, -1, 1e-5f) << "faces the ray";
    const auto behind = pickMeshes(sc, ray, 1e6f, [](size_t m) { return m != 1; });
    ASSERT_TRUE(behind);
    EXPECT_EQ(behind->uid, 7);
    EXPECT_FALSE(pickMeshes(sc, ray, 250)) << "beyond maxDist";
    EXPECT_FALSE(pickMeshes(sc, Ray{{0, 150, 20}, {1, 0, 0}}, 1e6f)) << "past the quads' edge";
    EXPECT_EQ(introUidOfMesh("x @dormant @intro 123 @section 2"), 123);
    EXPECT_FALSE(introUidOfMesh("x @imf rock"));
}
