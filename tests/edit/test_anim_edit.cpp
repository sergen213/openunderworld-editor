// Animation editing without game data (edit/AnimEdit, edit/AnimImport, Project animations/, Commands::setAnimEdits):
// the clip operations, the project's animation documents (save / open / Save As / autosave / validation), edits as undoable
// transactions, and glTF / BVH import and export on a synthetic skeleton.
#include "edit/AnimEdit.hpp"
#include "edit/AnimImport.hpp"
#include "edit/Commands.hpp"
#include "edit/History.hpp"
#include "edit/Project.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>

using namespace ou;
using namespace ou::edit;
namespace ae = ou::edit::animedit;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / ("ou-animedit-test-" + std::to_string(::getpid()) + "-" + name)) {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() { fs::remove_all(path); }
};

scene::Skeleton chain(size_t n) { // a spine going up with an arm off bone 1
    scene::Skeleton sk;
    for (size_t i = 0; i < n; ++i) {
        scene::Bone b;
        b.parent = i == 0 ? -1 : (i == n - 1 ? 1 : int(i) - 1);
        b.pivot[2] = i == 0 ? 100.0f : 40.0f;
        if (i == n - 1) b.pivot[0] = 30.0f, b.pivot[2] = 0.0f;
        sk.bones.push_back(b);
    }
    sk.origin = "test";
    return sk;
}

anim::Clip ramp(uint16_t keys = 6, size_t segs = 4) {
    anim::Clip c;
    c.keyCount = keys, c.timePerKey = 100, c.tracks.resize(segs);
    for (uint16_t k = 0; k < keys; ++k) {
        c.tracks[0][6].push_back(float(k));      // root trans x walks
        c.tracks[0][7].push_back(0.0f);
        c.tracks[0][8].push_back(100.0f);        // z at the bind pivot
        c.tracks[1][0].push_back(0.1f * float(k)); // rot x ramps
        c.tracks[1][1].push_back(0.0f);
        c.tracks[1][2].push_back(0.0f);
    }
    return c;
}

} // namespace

TEST(AnimEditOps, ValueAndDefaults) {
    const auto sk = chain(4);
    auto c = ramp();
    EXPECT_FLOAT_EQ(ae::valueAt(c, &sk, 2, 8, 0), 40.0f) << "an empty track reads the bind pivot";
    EXPECT_FLOAT_EQ(ae::valueAt(c, &sk, 2, 4, 3), 1.0f) << "scale defaults to 1";
    ASSERT_EQ(ae::setValue(c, &sk, 2, 0, 3, 0.5f), "");
    EXPECT_EQ(c.tracks[2][0].size(), 6u) << "the channel became a full track";
    EXPECT_FLOAT_EQ(c.tracks[2][0][3], 0.5f);
    EXPECT_FLOAT_EQ(c.tracks[2][0][0], 0.0f);
    EXPECT_NE(ae::setValue(c, &sk, 2, 0, 9, 1.0f), "") << "key outside the clip";
    EXPECT_NE(ae::setValue(c, &sk, 9, 0, 1, 1.0f), "") << "no such segment";
}

TEST(AnimEditOps, InsertDeleteDuplicateMoveTrim) {
    const auto sk = chain(4);
    auto c = ramp();
    ASSERT_EQ(ae::insertKeys(c, &sk, 1, 2), "");
    ASSERT_EQ(c.keyCount, 8);
    EXPECT_NEAR(c.tracks[1][0][2], 0.1f + 0.1f / 3, 1e-5) << "the new keys sit between key 1 and 2";
    EXPECT_EQ(c.tracks[1][0].size(), 8u);
    ASSERT_EQ(ae::deleteKeys(c, 2, 3), "");
    EXPECT_EQ(c.keyCount, 6);
    EXPECT_FLOAT_EQ(c.tracks[1][0][2], 0.2f);
    ASSERT_EQ(ae::duplicateKeys(c, &sk, 4, 5), "");
    EXPECT_EQ(c.keyCount, 8);
    EXPECT_FLOAT_EQ(c.tracks[1][0][6], 0.4f);
    EXPECT_FLOAT_EQ(c.tracks[1][0][7], 0.5f);
    c = ramp();
    ASSERT_EQ(ae::moveKeys(c, 0, 1, 3), "");
    EXPECT_EQ(c.keyCount, 6);
    EXPECT_FLOAT_EQ(c.tracks[1][0][3], 0.0f) << "keys 0..1 now at 3..4";
    EXPECT_FLOAT_EQ(c.tracks[1][0][0], 0.2f) << "the keys they passed moved the other way";
    EXPECT_NE(ae::moveKeys(c, 3, 4, 0), "");
    ASSERT_EQ(ae::trim(c, 1, 3), "");
    EXPECT_EQ(c.keyCount, 3);
    EXPECT_EQ(c.tracks[0][6].size(), 3u);
    EXPECT_NE(ae::deleteKeys(c, 0, 1), "") << "two keys stay";
}

TEST(AnimEditOps, TimeSpeedReverseLoop) {
    const auto sk = chain(4);
    auto c = ramp(5);
    ASSERT_EQ(ae::reverse(c), "");
    EXPECT_FLOAT_EQ(c.tracks[1][0][0], 0.4f);
    EXPECT_FLOAT_EQ(c.tracks[1][0][4], 0.0f);
    ASSERT_EQ(ae::reverse(c), "");
    ASSERT_EQ(ae::retime(c, &sk, 9), "");
    EXPECT_EQ(c.keyCount, 9);
    EXPECT_EQ(c.timePerKey, 50) << "the duration is kept: 4 x 100 over 8 steps";
    EXPECT_NEAR(c.tracks[1][0][8], 0.4f, 1e-6);
    EXPECT_NEAR(c.tracks[1][0][1], 0.05f, 1e-6);
    ASSERT_EQ(ae::scaleKeys(c, &sk, 0, 8, 5), "");
    EXPECT_EQ(c.keyCount, 5);
    ASSERT_EQ(ae::setSpeed(c, 200), "");
    EXPECT_EQ(c.timePerKey, 200);
    EXPECT_NE(ae::setSpeed(c, 0), "");
    ASSERT_EQ(ae::loopBlend(c, &sk, 2), "");
    EXPECT_FLOAT_EQ(c.tracks[1][0].back(), c.tracks[1][0].front()) << "a cycle: the last key is the first";
    EXPECT_NE(ae::loopBlend(c, &sk, 5), "");
}

TEST(AnimEditOps, RootMotionPasteMirror) {
    const auto sk = chain(4);
    auto c = ramp();
    ASSERT_EQ(ae::rootMotionScale(c, &sk, 2.0f, 1), "");
    EXPECT_FLOAT_EQ(c.tracks[0][6][5], 10.0f) << "x doubled from key 0";
    ASSERT_EQ(ae::rootMotionZero(c, &sk, 1), "");
    EXPECT_FLOAT_EQ(c.tracks[0][6][5], 0.0f);
    EXPECT_FLOAT_EQ(c.tracks[0][8][5], 100.0f) << "z untouched";
    c = ramp();
    const auto block = ae::copyKeys(c, &sk, 1, 2);
    ASSERT_EQ(block.count, 2u);
    ASSERT_EQ(ae::pasteKeys(c, &sk, block, 4, false), "");
    EXPECT_EQ(c.keyCount, 6);
    EXPECT_FLOAT_EQ(c.tracks[1][0][4], 0.1f);
    EXPECT_FLOAT_EQ(c.tracks[1][0][5], 0.2f);
    ASSERT_EQ(ae::pasteKeys(c, &sk, block, 0, true), "");
    EXPECT_EQ(c.keyCount, 8);
    EXPECT_FLOAT_EQ(c.tracks[1][0][0], 0.1f);
    const auto before = ramp();
    auto m = before;
    ASSERT_EQ(ae::mirror(m, &sk), "");
    auto back = m;
    ASSERT_EQ(ae::mirror(back, &sk), "");
    for (uint32_t k = 0; k < before.keyCount; ++k)
        for (size_t s = 0; s < 4; ++s)
            for (int ch = 0; ch < 9; ++ch) EXPECT_NEAR(ae::valueAt(back, &sk, s, ch, k), ae::valueAt(before, &sk, s, ch, k), 1e-4) << "mirror twice = the clip";
}

TEST(AnimEditOps, EulerAndAxisAngle) {
    for (const glm::vec3 e : {glm::vec3(10, 20, 30), glm::vec3(-80, 5, 170), glm::vec3(0, 89, 0), glm::vec3(120, -45, 10)}) {
        const glm::vec3 v = ae::fromEulerDeg(e);
        const glm::vec3 back = ae::eulerDeg(v);
        const glm::vec3 again = ae::fromEulerDeg(back, v);
        EXPECT_LT(glm::length(again - v), 1e-3f) << "the Euler angles name the same rotation";
        const glm::mat3 a = anim::rotationFromVector(v), b = anim::rotationFromVector(again);
        for (int i = 0; i < 3; ++i) EXPECT_LT(glm::length(a[i] - b[i]), 1e-3f);
    }
    // continuity: a rotation near 180 degrees keeps the vector near the previous key's
    const glm::vec3 prev(3.1f, 0, 0);
    const glm::vec3 v = ae::axisAngleFromQuat(glm::angleAxis(-3.16f, glm::vec3(1, 0, 0)), prev);
    EXPECT_NEAR(v.x, 3.1232f, 1e-3) << "continues past pi instead of flipping";
}

TEST(AnimEditOps, DocumentRoundTrip) {
    anim::ObjectAnimEdits e;
    anim::ClipEdit ce;
    ce.animId = 30000, ce.name = "wave", ce.clip = ramp(), ce.clip.id = 30000;
    ce.commands = std::vector<anim::ClipCommand>{anim::ClipCommand::make(3, 0x10)};
    ae::putEdit(e, ce);
    anim::ClipEdit repl;
    repl.animId = 12, repl.clip = ramp(4), repl.clip.id = 12;
    ae::putEdit(e, repl);
    std::string object;
    const auto back = ae::fromJson(json::parse(ae::toJson("lara", e)), &object);
    EXPECT_EQ(object, "lara");
    ASSERT_EQ(back.clips.size(), 2u);
    EXPECT_EQ(back, e);
    EXPECT_EQ(ae::nextAnimId(e, 100), 30001u);
    EXPECT_EQ(ae::uniqueName("wave", {"wave", "wave_2"}), "wave_3");
    ae::removeEdit(e, 12);
    EXPECT_EQ(e.clips.size(), 1u);
}

namespace {
struct ProjectFixture {
    TempDir t;
    Project p;
    History h;
    Commands c;
    explicit ProjectFixture(const std::string& n)
        : t(n), p(Project::create(t.path / "proj", "Anim", t.path / "nogame")), c(p, h, [](const std::string&) -> std::optional<formats::Unit> { return std::nullopt; }) {}
    // The document of `object` after setting clip `animId` to `clip`.
    json doc(const std::string& object, uint32_t animId, anim::Clip clip, std::string name = {}) {
        anim::ObjectAnimEdits e;
        if (const json j = p.anim(object); !j.is_null()) e = ae::fromJson(j);
        anim::ClipEdit ce;
        ce.animId = animId, ce.name = std::move(name), ce.clip = std::move(clip), ce.clip.id = animId;
        ae::putEdit(e, std::move(ce));
        return json::parse(ae::toJson(object, e));
    }
};
std::string snap(const Project& p) {
    std::string s;
    for (const auto& [o, d] : p.animations()) s += "== " + o + "\n" + d.dump(2);
    return s;
}
} // namespace

TEST(AnimEditProject, UndoRedoByteForByte) {
    ProjectFixture f("undo");
    const std::string empty = snap(f.p);
    ASSERT_TRUE(f.c.setAnimEdits("lara", f.doc("lara", 7, ramp(), "wave"), "Add clip wave").ok);
    const std::string one = snap(f.p);
    EXPECT_NE(one, empty);
    EXPECT_EQ(f.h.size(), 1u);
    auto clip = ramp();
    clip.tracks[1][0][2] = 9.0f;
    ASSERT_TRUE(f.c.setAnimEdits("lara", f.doc("lara", 7, clip, "wave"), "Set key value", 77).ok);
    ASSERT_TRUE(f.c.setAnimEdits("lara", f.doc("lara", 7, clip, "wave"), "Set key value", 77).ok) << "an identical document is a no-op";
    EXPECT_EQ(f.h.size(), 2u);
    clip.tracks[1][0][3] = 8.0f;
    ASSERT_TRUE(f.c.setAnimEdits("lara", f.doc("lara", 7, clip, "wave"), "Set key value", 77).ok);
    EXPECT_EQ(f.h.size(), 2u) << "a drag with one merge key is one undo step";
    f.c.endDrag();
    const std::string two = snap(f.p);
    ASSERT_TRUE(f.c.undo());
    EXPECT_EQ(snap(f.p), one);
    ASSERT_TRUE(f.c.undo());
    EXPECT_EQ(snap(f.p), empty);
    EXPECT_TRUE(f.p.animations().empty());
    ASSERT_TRUE(f.c.redo());
    ASSERT_TRUE(f.c.redo());
    EXPECT_EQ(snap(f.p), two);
    // an emptied document removes the object
    ASSERT_TRUE(f.c.setAnimEdits("lara", json::parse(ae::toJson("lara", anim::ObjectAnimEdits{})), "Revert").ok);
    EXPECT_TRUE(f.p.animations().empty());
    ASSERT_TRUE(f.c.undo());
    EXPECT_EQ(snap(f.p), two);
}

TEST(AnimEditProject, RefusesWhatTheEngineCannotEncode) {
    ProjectFixture f("refuse");
    EXPECT_FALSE(f.c.setAnimEdits("cat", f.doc("lara", 7, ramp(), "wave"), "x").ok) << "names another object";
    auto bad = ramp();
    bad.tracks[1][0].pop_back();
    EXPECT_FALSE(f.c.setAnimEdits("lara", f.doc("lara", 7, bad, "wave"), "x").ok) << "a track shorter than keyCount";
    EXPECT_FALSE(f.c.setAnimEdits("lara", json{{"format", "nope"}}, "x").ok);
    EXPECT_TRUE(f.p.animations().empty());
    EXPECT_EQ(f.h.size(), 0u);
}

TEST(AnimEditProject, SaveOpenSaveAsAutosave) {
    ProjectFixture f("files");
    ASSERT_TRUE(f.c.setAnimEdits("lara", f.doc("lara", 7, ramp(), "wave"), "Add clip").ok);
    ASSERT_TRUE(f.c.setAnimEdits("cat_panther", f.doc("cat_panther", 3, ramp(3)), "Edit clip").ok);
    f.p.autosave();
    EXPECT_TRUE(fs::exists(f.p.dir() / ".autosave" / "animations" / "lara.json"));
    EXPECT_EQ(f.p.recoverable(), (std::vector<std::string>{"animations/cat_panther", "animations/lara"})) << "never saved: both are recoverable";
    f.p.save();
    EXPECT_TRUE(fs::exists(f.p.dir() / "animations" / "lara.json"));
    EXPECT_FALSE(fs::exists(f.p.dir() / ".autosave" / "animations" / "lara.json")) << "a save drops the autosaves";
    EXPECT_TRUE(f.p.recoverable().empty());
    const Project back = Project::open(f.p.dir());
    EXPECT_EQ(snap(back), snap(f.p));
    EXPECT_EQ(back.animSet().size(), 2u);
    EXPECT_EQ(back.animSet().at("lara").clips[0].name, "wave");
    // Save As copies the files and writes the unsaved state
    ASSERT_TRUE(f.c.setAnimEdits("lara", f.doc("lara", 8, ramp(2), "second"), "Add clip").ok);
    f.p.saveAs(f.t.path / "copy", f.t.path / "nogame");
    EXPECT_TRUE(fs::exists(f.t.path / "copy" / "animations" / "cat_panther.json"));
    EXPECT_EQ(Project::open(f.t.path / "copy").animSet().at("lara").clips.size(), 2u);
    // reverting one object's edits removes its file at the next save
    ASSERT_TRUE(f.c.setAnimEdits("cat_panther", nullptr, "Revert").ok);
    f.p.save();
    EXPECT_FALSE(fs::exists(f.p.dir() / "animations" / "cat_panther.json"));
    EXPECT_TRUE(fs::exists(f.p.dir() / "animations" / "lara.json"));
    // an autosave newer than the file is offered and recovered
    f.p.autosave();
    ASSERT_TRUE(f.c.setAnimEdits("lara", f.doc("lara", 9, ramp(2), "third"), "Add clip").ok);
    f.p.autosave();
    Project again = Project::open(f.p.dir());
    EXPECT_EQ(again.recoverable(), (std::vector<std::string>{"animations/lara"}));
    again.recover("animations/lara");
    EXPECT_EQ(again.animSet().at("lara").clips.size(), 3u);
    again.discardAutosaves();
    EXPECT_TRUE(again.recoverable().empty());
}

TEST(AnimEditProject, MalformedFilesAreRefusedAtOpen) {
    ProjectFixture f("open");
    fs::create_directories(f.p.dir() / "animations");
    { std::ofstream(f.p.dir() / "animations" / "lara.json") << "{"; }
    EXPECT_THROW(Project::open(f.p.dir()), ProjectError);
    { std::ofstream(f.p.dir() / "animations" / "lara.json") << ae::toJson("cat", anim::ObjectAnimEdits{}); }
    EXPECT_THROW(Project::open(f.p.dir()), ProjectError) << "names another object than the file";
    { std::ofstream(f.p.dir() / "animations" / "lara.json") << R"({"format":"ou-anim-overrides","version":99,"object":"lara","clips":[]})"; }
    EXPECT_THROW(Project::open(f.p.dir()), ProjectError) << "newer than this editor";
}

// ---- import / export ------------------------------------------------------------------------------------------------

namespace {
// A BVH of a chain matching chain(4): bone 0 root, 1 child, 2 child of 1, 3 (the arm) child of 1; Y-up centimetres.
std::string bvh(const fs::path& path) {
    std::ofstream f(path);
    f << "HIERARCHY\nROOT hips\n{\n OFFSET 0 100 0\n CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation\n"
         " JOINT spine\n {\n  OFFSET 0 40 0\n  CHANNELS 3 Zrotation Xrotation Yrotation\n"
         "  JOINT head\n  {\n   OFFSET 0 40 0\n   CHANNELS 3 Zrotation Xrotation Yrotation\n   End Site\n   {\n    OFFSET 0 10 0\n   }\n  }\n"
         "  JOINT arm\n  {\n   OFFSET 30 0 0\n   CHANNELS 3 Zrotation Xrotation Yrotation\n   End Site\n   {\n    OFFSET 10 0 0\n   }\n  }\n }\n}\n"
         "MOTION\nFrames: 5\nFrame Time: 0.0333333\n";
    for (int k = 0; k < 5; ++k) f << 0 << " " << 100 << " " << 10 * k << " 0 0 0  0 " << 15 * k << " 0  0 0 0  0 0 0\n";
    return path.string();
}
} // namespace

TEST(AnimImport, BvhRetargetsOnASkeleton) {
    TempDir t("bvh");
    const auto sk = chain(4);
    const auto src = readBvh(bvh(t.path / "walk.bvh"));
    ASSERT_EQ(src.joints.size(), 4u);
    ASSERT_EQ(src.clips.size(), 1u);
    ImportOptions opt;
    opt.frame = defaultFrame(src);
    EXPECT_EQ(opt.frame.scale, kGameUnitsPerMetre / 100);
    const BoneMap map = autoMap(sk, src, opt);
    ASSERT_EQ(map.joint.size(), 4u);
    EXPECT_EQ(map.joint, (std::vector<int>{0, 1, 2, 3})) << "the rigs line up by position and hierarchy";
    EXPECT_EQ(map.how[0], "position");
    size_t mapped = 0;
    const auto report = mapReport(sk, src, map, &mapped);
    EXPECT_EQ(mapped, 4u);
    EXPECT_FALSE(report.empty());
    const anim::Clip clip = retarget(sk, src, 0, map, opt);
    EXPECT_EQ(clip.keyCount, 5) << "0.1333 s at 30 Hz: 5 keys";
    EXPECT_EQ(clip.timePerKey, 100);
    // spine turned about the file's X axis (also game X) by 15 degrees per key
    const float angle = glm::radians(60.0f);
    EXPECT_NEAR(glm::length(ae::rotationAt(clip, &sk, 1, 4)), angle, 2e-2f);
    EXPECT_NEAR(std::abs(ae::rotationAt(clip, &sk, 1, 4).x), angle, 2e-2f);
    EXPECT_LT(glm::length(ae::rotationAt(clip, &sk, 1, 0)), 1e-5f);
    // the root walks along the file's Z: game -Y (the stride follows the skeleton / source height ratio)
    const float walk = ae::translationAt(clip, &sk, 0, 4).y - ae::translationAt(clip, &sk, 0, 0).y;
    EXPECT_LT(walk, -10.0f);
    EXPECT_EQ(ae::validate(clip), "");
    // no mapping at all: refused
    BoneMap none = map;
    std::ranges::fill(none.joint, -1);
    EXPECT_THROW(retarget(sk, src, 0, none, opt), std::runtime_error);
    EXPECT_THROW(retarget(sk, src, 4, map, opt), std::runtime_error);
    // yaw option turns the facing about the vertical axis
    ImportOptions yawed = opt;
    yawed.yawDeg = 90;
    const anim::Clip y = retarget(sk, src, 0, map, yawed);
    EXPECT_NEAR(ae::translationAt(y, &sk, 0, 4).x - ae::translationAt(y, &sk, 0, 0).x, -walk, 0.5f);
    yawed.inPlace = true;
    EXPECT_NEAR(ae::translationAt(retarget(sk, src, 0, map, yawed), &sk, 0, 4).x, 0.0f, 1e-3f);
}

TEST(AnimImport, BvhMalformed) {
    TempDir t("bvhbad");
    { std::ofstream(t.path / "a.bvh") << "NOPE"; }
    EXPECT_THROW(readBvh(t.path / "a.bvh"), std::runtime_error);
    { std::ofstream(t.path / "b.bvh") << "HIERARCHY\nROOT a\n{\n OFFSET 0 0 0\n CHANNELS 3 Xrotation Yrotation Zrotation\n}\nMOTION\nFrames: 0\nFrame Time: 0.03\n"; }
    EXPECT_THROW(readBvh(t.path / "b.bvh"), std::runtime_error) << "no frames";
    EXPECT_THROW(readAnimationFile(t.path / "c.fbx"), std::runtime_error);
}

TEST(AnimImport, GltfExportThenImportRoundTrips) {
    TempDir t("gltf");
    const auto sk = chain(4);
    scene::SceneData model;
    model.skeletons.push_back(sk);
    scene::MeshData m;
    m.skeleton = 0;
    for (int i = 0; i < 3; ++i) {
        scene::Vertex v{};
        v.position[0] = float(i), v.position[2] = 1.0f;
        m.vertices.push_back(v);
        m.indices.push_back(uint32_t(i));
        scene::SkinInfluence s;
        s.bone[0] = uint16_t(i), s.weight[0] = 255;
        m.skin.push_back(s);
    }
    scene::SubMesh sm;
    sm.firstIndex = 0, sm.indexCount = 3;
    m.submeshes.push_back(sm);
    m.origin = "tri";
    model.meshes.push_back(m);
    anim::Clip clip = ramp(8);
    clip.tracks[2][1] = {0, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f};
    clip.tracks[2][0] = std::vector<float>(8, 0.0f);
    clip.tracks[2][2] = std::vector<float>(8, 0.0f);
    const auto exported = exportClipGltf(model, 0, clip, "walk", t.path, "model");
    ASSERT_GE(exported.files.size(), 3u);
    const auto src = readGltfAnimations(t.path / "model.gltf");
    ASSERT_EQ(src.joints.size(), 4u);
    ASSERT_EQ(src.clips.size(), 1u);
    EXPECT_EQ(src.clips[0].name, "walk");
    EXPECT_NEAR(src.clips[0].duration, 7 * 100 / 3000.0, 1e-5);
    ImportOptions opt;
    opt.frame.scale = 1.0f; // the export keeps game units: only the root node converts them
    opt.frame.yUp = true;   // ... and turns Z-up to Y-up, which an import turns back
    const BoneMap map = autoMap(sk, src, opt);
    EXPECT_EQ(map.joint, (std::vector<int>{0, 1, 2, 3}));
    EXPECT_EQ(map.how[2], "name") << "the exporter's 'bone N' names";
    opt.frame.scale = kGameUnitsPerMetre;
    const anim::Clip back = retarget(sk, src, 0, map, opt);
    ASSERT_EQ(back.keyCount, clip.keyCount);
    for (uint32_t k = 0; k < clip.keyCount; ++k)
        for (size_t s = 1; s < 3; ++s) EXPECT_LT(glm::length(ae::rotationAt(back, &sk, s, k) - ae::rotationAt(clip, &sk, s, k)), 2e-3f) << "bone " << s << " key " << k;
    EXPECT_NEAR(ae::translationAt(back, &sk, 0, 7).x - ae::translationAt(back, &sk, 0, 0).x, 7.0f, 0.1f) << "root motion survives";
}
