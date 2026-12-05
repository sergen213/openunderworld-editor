// Undo audit: every Commands operation is one undo step with a label that says what it did; undo gives back the
// project byte for byte (what a save would write: every document's file and every graph), redo the edited state.
#include "edit/Clipboard.hpp"
#include "edit/Commands.hpp"
#include "edit/History.hpp"
#include "edit/Project.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <functional>

using namespace ou;
using namespace ou::edit;
namespace fs = std::filesystem;

namespace {

formats::Unit unit() {
    formats::Unit u;
    for (int32_t uid : {100, 101, 102, 103}) {
        formats::Intro in{};
        in.uniqueId = uid, in.objectId = uint16_t(uid - 97), in.position[0] = float(uid);
        std::ranges::fill(in.scale, 1.0f);
        u.intros.push_back(in);
    }
    u.intros[1].data = cdc::Pointer{1, 0x40}; // 101: a watervolume with data
    formats::ImfPlacement imf{};
    for (int i = 0; i < 4; ++i) imf.matrix[5 * i] = 1;
    u.imfs = {imf};
    scene::Light l;
    l.position[0] = 5, l.radius = 300;
    u.environment.lights = {l};
    return u;
}

// The project as save() would write it (non-empty documents, graphs), plus the editor settings.
std::string snapshot(const Project& p) {
    std::string s = p.settings().dump() + "\n";
    for (const auto& [name, d] : p.documents())
        if (!d.empty()) s += "== " + name + "\n" + d.toJson();
    for (const auto& [name, g] : p.graphs()) s += "== graph " + name + "\n" + g.dump(2);
    for (const auto& [name, a] : p.animations()) s += "== anim " + name + "\n" + a.dump(2);
    return s;
}

struct Fixture {
    fs::path dir = fs::temp_directory_path() / ("ou-edit-undo-" + std::to_string(::getpid()));
    Project p;
    History h;
    Commands c;
    Fixture() : p((fs::remove_all(dir), Project::create(dir, "Undo", dir / "nogame"))), c(p, h, [](const std::string& u) -> std::optional<formats::Unit> {
                    if (u == "u1" || u == "u2") return unit();
                    return std::nullopt;
                }) {}
    ~Fixture() { fs::remove_all(dir); }

    // Runs `op` (one undo step labelled `label`), then undo (byte-identical to before) and redo (identical to after).
    void check(const std::string& label, const std::function<Result()>& op) {
        SCOPED_TRACE(label);
        const std::string before = snapshot(p);
        const size_t steps = h.size();
        const Result r = op();
        ASSERT_TRUE(r.ok) << r.error;
        const std::string after = snapshot(p);
        ASSERT_NE(after, before) << "the operation changed nothing";
        ASSERT_EQ(h.size(), steps + 1) << "one undo step";
        EXPECT_EQ(h.undoLabel(), label);
        ASSERT_TRUE(c.undo());
        EXPECT_EQ(snapshot(p), before) << "undo restores the project byte for byte";
        EXPECT_EQ(h.redoLabel(), label);
        ASSERT_TRUE(c.redo());
        EXPECT_EQ(snapshot(p), after) << "redo restores the edit byte for byte";
    }
};

const Key i100{"u1", Kind::Intro, 100}, i101{"u1", Kind::Intro, 101}, i102{"u1", Kind::Intro, 102}, i103{"u1", Kind::Intro, 103};
const Key imf0{"u1", Kind::Imf, 0}, light0{"u1", Kind::Light, 0};

} // namespace

TEST(Undo, TransformsAreLabelledByWhatChanged) {
    Fixture f;
    const auto set = [&](const Key& k, Transform t) { return f.c.setTransform(std::span(&k, 1), std::span(&t, 1)); };
    f.check("Move intro:100", [&] { return set(i100, {{100, 5, 0}, {}, glm::vec3(1)}); });
    f.check("Rotate intro:100", [&] { return set(i100, {{100, 5, 0}, {0, 0, 1.5f}, glm::vec3(1)}); });
    f.check("Scale intro:100", [&] { return set(i100, {{100, 5, 0}, {0, 0, 1.5f}, glm::vec3(2)}); });
    f.check("Transform intro:100", [&] { return set(i100, {{100, 5, 0}, {0, 1, 0}, glm::vec3(3)}); });
    f.check("Rotate imf:0", [&] { return set(imf0, {{0, 0, 0}, {0, 0.5f, 0}, glm::vec3(1)}); });
    f.check("Scale imf:0", [&] { return set(imf0, {{0, 0, 0}, {0, 0.5f, 0}, glm::vec3(2)}); });
    f.check("Move light:0", [&] { return set(light0, {{7, 8, 9}, {}, glm::vec3(1)}); });
    // Multi-selection: a rotation about the pivot also moves positions: still a "Rotate".
    const Key two[] = {i102, i103};
    const Transform rotated[] = {{{0, 102, 0}, {0, 0, 1}, glm::vec3(1)}, {{0, 103, 0}, {0, 0, 1}, glm::vec3(1)}};
    f.check("Rotate 2 instances", [&] { return f.c.setTransform(two, rotated); });
    const Transform moved[] = {{{1, 102, 0}, {0, 0, 1}, glm::vec3(1)}, {{1, 103, 0}, {0, 0, 1}, glm::vec3(1)}};
    f.check("Move 2 instances", [&] { return f.c.setTransform(two, moved); });

    // A gizmo drag of five steps merges into one undo step under its first step's label.
    const std::string before = snapshot(f.p);
    for (int i = 1; i <= 5; ++i) {
        const Transform t{{100, 5, 0}, {0, 1, 0.1f * float(i)}, glm::vec3(3)};
        ASSERT_TRUE(f.c.setTransform(std::span(&i100, 1), std::span(&t, 1), 7).ok);
    }
    f.c.endDrag();
    EXPECT_EQ(f.h.undoLabel(), "Rotate intro:100");
    f.c.undo();
    EXPECT_EQ(snapshot(f.p), before);
}

TEST(Undo, PropertiesAndUnitSettings) {
    Fixture f;
    f.check("Set objectId of intro:100", [&] { return f.c.setProperty(i100, "objectId", 44); });
    f.check("Set flags of intro:100", [&] { return f.c.setProperty(i100, "flags", std::vector<int>{1, 0, 0, 0}); });
    f.check("Set values/radius of light:0", [&] { return f.c.setProperty(light0, "values/radius", 1234.0); });
    f.check("Set values/lit of light:0", [&] { return f.c.setProperty(light0, "values/lit", false); });
    f.check("Set fogFar of u1's environment", [&] { return f.c.setEnvironment("u1", "fogFar", 4321.0); });
    f.check("Reset the environment of u1", [&] { return f.c.setEnvironment("u1", "", nullptr); });
    formats::WaterValues w;
    w.halfExtents = {100, 200, 50};
    formats::UnitOverrides water;
    water.water[0] = {w, w};
    const json original = json::parse(formats::overridesToJson("u1", water))["water"]["0"]["values"];
    f.check("Set depth of water 101", [&] { return f.c.setWater("u1", 101, original, "depth", 40.0); });
    f.check("Reset water 101 of u1", [&] { return f.c.setWater("u1", 101, original, "", nullptr); });
    f.check("Disable terrain group 3 of u1", [&] { return f.c.setTerrainGroup("u1", 3, false); });
}

TEST(Undo, CreateDeleteDuplicatePlacePaste) {
    Fixture f;
    f.check("Create object 12", [&] { return f.c.create("u1", 12, {{1, 2, 3}, {}, glm::vec3(1)}); });
    f.check("Duplicate intro:100", [&] { return f.c.duplicate(std::span(&i100, 1), {0, 50, 0}); });
    const Key both[] = {i102, i103};
    f.check("Duplicate 2 instances", [&] { return f.c.duplicate(both); });
    f.check("Delete intro:100", [&] { return f.c.remove(std::span(&i100, 1)); });
    f.check("Delete 2 instances", [&] { return f.c.remove(both); });
    const json sphere = {{"type", 2}, {"half", {0, 0, 0}}, {"radius", 300.0}, {"oneSided", false}};
    Result placed;
    f.check("Place object 9", [&] { return placed = f.c.place("u1", 9, {{5, 5, 5}, {}, glm::vec3(1)}, std::nullopt, {0, 0, 0, 0}, sphere); });
    const Key volume = placed.created.at(0);
    f.check("Set radius of trigger " + std::to_string(volume.id), [&] { return f.c.setTrigger("u1", int32_t(volume.id), nullptr, "radius", 450.0); });
    f.check("Delete " + volume.local(), [&] { return f.c.remove(std::span(&volume, 1)); });

    const auto text = copyItems(f.c, f.p, std::span(&i101, 1));
    ASSERT_TRUE(std::holds_alternative<json>(text));
    f.check("Paste 1 object(s)", [&] { return pasteItems(f.c, std::get<json>(text).dump(), "u1", {9, 9, 9}); });
}

TEST(Undo, GroupsMetadataAndBatches) {
    Fixture f;
    const Key two[] = {i100, i102};
    f.check("Group 2 instances as doors", [&] { return f.c.setMeta(two, "group", "doors"); });
    f.check("Ungroup 2 instances", [&] { return f.c.setMeta(two, "group", nullptr); });
    f.check("Rename intro:100", [&] { return f.c.rename(i100, "Front door"); });
    f.check("Hide 2 instances", [&] { return f.c.setMeta(two, "hidden", true); });
    f.check("Show 2 instances", [&] { return f.c.setMeta(two, "hidden", false); });
    f.check("Lock intro:102", [&] { return f.c.setMeta(std::span(&i102, 1), "locked", true); });
    f.check("Move intro:100 to layer props", [&] { return f.c.setMeta(std::span(&i100, 1), "layer", "props"); });
    f.check("Set the tags of intro:100", [&] { return f.c.setMeta(std::span(&i100, 1), "tags", json::array({"a", "b"})); });
    // Replace type of a multi-selection (edit/Organize's "Replace"): one batch, one undo step.
    const Key pair[] = {i100, i103};
    f.check("Replace with object 77", [&] {
        f.c.beginBatch();
        for (const Key& k : pair)
            if (const auto r = f.c.setProperty(k, "objectId", 77); !r.ok) return f.c.endBatch("", false), r;
        return f.c.endBatch("Replace with object 77");
    });
}

TEST(Undo, AssetsDocumentsGraphsSounds) {
    Fixture f;
    f.check("Place project mesh assets/rock.oumesh", [&] { return f.c.placeMesh("u1", "assets/rock.oumesh", {{1, 2, 3}, {}, glm::vec3(1)}, true); });
    const int32_t uid = f.p.find("u1")->section("meshes").begin().value()["uid"];
    json rec = f.p.find("u1")->get("meshes", std::to_string(uid));
    rec["asset"] = "assets/boulder.oumesh"; // mesh assignment
    f.check("Assign assets/boulder.oumesh to project mesh " + std::to_string(uid), [&] { return f.c.setMesh("u1", uid, rec); });
    rec["position"] = {4, 5, 6};
    f.check("Edit project mesh " + std::to_string(uid), [&] { return f.c.setMesh("u1", uid, rec); });
    f.check("Remove project mesh " + std::to_string(uid), [&] { return f.c.setMesh("u1", uid, nullptr); });

    Document variant("u1");
    variant.set("intros", "100", {{"deleted", true}});
    variant.set("editor", "intro:102", {{"label", "kept"}});
    f.check("Load level variant", [&] { return f.c.replaceDocument("u1", variant, "Load level variant"); });

    const json graph = {{"schema", "ou-event-graph"}, {"version", 1}, {"unit", "u1"}, {"nodes", json::array()}};
    f.check("Add graph", [&] { return f.c.setGraph("u1", graph, "Add graph"); });
    f.check("Move emitter", [&] {
        return f.c.setSfxMarker("u1", 0, {{"id", 1}, {"original", {0, 0, 0}}, {"position", {1, 2, 3}}}, "Move emitter");
    });
}
