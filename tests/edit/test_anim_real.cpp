// The Animation panel's data (edit::AnimSubject) on the real game data (skipped without OU_GAME_DIR; run with absolute
// scratch XDG dirs): clips decode as the game decodes them, poses skin the model, root motion, events and patterns.
#include "edit/Anim.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <iostream>

#include "game/Game.hpp"

using namespace ou;

namespace {

const char* gameDir() { return std::getenv("OU_GAME_DIR"); }

float maxDiff(const scene::MeshData& a, const scene::MeshData& b) {
    float d = 0;
    for (size_t i = 0; i < a.vertices.size() && i < b.vertices.size(); ++i)
        for (int k = 0; k < 3; ++k) d = std::max(d, std::abs(a.vertices[i].position[k] - b.vertices[i].position[k]));
    return d;
}

} // namespace

TEST(AnimReal, LaraClipsMatchTheGameAndPose) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const edit::AnimSubject s = edit::loadAnimSubject(bf, "lara");
    ASSERT_GE(s.skeleton, 0);
    ASSERT_FALSE(s.model.meshes.empty());
    const auto decoded = std::ranges::count_if(s.clips, [](const edit::ClipInfo& c) { return c.clip.has_value(); });
    EXPECT_GT(decoded, 100);
    // The game's own library (World's AnimLibrary) decodes the same clips from the same sections.
    const game::AnimLibrary lib = game::loadLaraAnims(bf);
    size_t compared = 0;
    for (const auto& [name, clip] : lib.clips) {
        const edit::ClipInfo* c = s.find(name);
        if (!c || !c->clip) continue;
        EXPECT_EQ(c->clip->id, clip.id) << name;
        EXPECT_EQ(c->clip->keyCount, clip.keyCount) << name;
        EXPECT_EQ(c->clip->tracks.size(), clip.tracks.size()) << name;
        ++compared;
    }
    EXPECT_GT(compared, 50u);
    EXPECT_EQ(s.skel()->bones.size(), lib.skeleton.bones.size());

    // A pose moves the skinned vertices off the bind pose, exactly as anim::skinVertices of the same palette.
    const edit::ClipInfo* moving = nullptr;
    float most = 0;
    for (const auto& c : s.clips) {
        if (!c.clip || c.clip->keyCount < 4) continue;
        const auto r = edit::rootMotion(*c.clip, *s.skel(), 16);
        if (const float h = glm::length(glm::vec2(r.back())); h > most) most = h, moving = &c;
    }
    ASSERT_TRUE(moving);
    std::cout << "most root motion: " << moving->name << " " << most << " units\n";
    EXPECT_GT(most, 200.0f); // locomotion / jump clips travel (the game moves her by them)
    const double t = moving->clip->durationSeconds() * 0.5;
    const auto local = edit::poseAt(*moving->clip, *s.skel(), t, false, true);
    EXPECT_EQ(local[0].trans, anim::bindPose(*s.skel())[0].trans); // in place: no root translation
    EXPECT_NE(edit::poseAt(*moving->clip, *s.skel(), t, false, false)[0].trans, local[0].trans);
    scene::SceneData posed = s.model;
    edit::skinModel(s, local, posed);
    EXPECT_GT(maxDiff(posed.meshes[0], s.model.meshes[0]), 5.0f);
    std::vector<scene::Vertex> direct;
    anim::skinVertices(s.model.meshes[0], anim::skinPalette(*s.skel(), anim::worldMatrices(*s.skel(), local)), direct);
    ASSERT_EQ(direct.size(), posed.meshes[0].vertices.size());
    EXPECT_EQ(maxDiff(posed.meshes[0], scene::MeshData{.vertices = direct}), 0.0f);

    // Clips carry command events (not bounded by the clip's own length: e.g. drop_to_ledgeb has frame 40 of 32);
    // patterns name clips of this list.
    size_t withEvents = 0, withPatterns = 0;
    for (const auto& c : s.clips) {
        withEvents += c.clip && !c.events.empty();
        for (const size_t p : c.patterns) {
            ASSERT_LT(p, s.patterns.size());
            EXPECT_NE(std::ranges::find(s.patterns[p].anims, uint16_t(c.listIndex)), s.patterns[p].anims.end());
        }
        withPatterns += !c.patterns.empty();
    }
    std::cout << s.clips.size() << " clips, " << withEvents << " with events, " << withPatterns << " in patterns, "
              << s.patterns.size() << " patterns\n";
    EXPECT_GT(withEvents, 0u);
    EXPECT_GT(withPatterns, 0u);
}

TEST(AnimReal, ScriptObjectSetMatchesTheRuntime) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    game::World w(game::UnitLoader([&bf](const std::string& n) { return game::loadUnitData(bf, n); }), "l2_cliffclimb",
                  game::loadLaraAnims(bf), std::nullopt);
    w.script().setBigfile(&bf);
    w.enemies().setBigfile(&bf);
    w.tick({});
    const script::Object* obj = nullptr;
    for (const auto& o : w.script().objects())
        if (o.graph && o.graph->set && o.graph->set->skeleton && !o.graph->set->clips.empty()) { obj = &o; break; }
    ASSERT_TRUE(obj) << "l2_cliffclimb has an anim-graph object";
    const edit::AnimSubject s = edit::loadAnimSubject(bf, obj->name);
    std::cout << obj->name << " (" << obj->uid << "): " << s.clips.size() << " clips\n";
    ASSERT_EQ(s.clips.size(), obj->graph->set->clips.size());
    for (size_t i = 0; i < s.clips.size(); ++i) {
        EXPECT_EQ(s.clips[i].name, obj->graph->set->names[i]);
        if (s.clips[i].clip) EXPECT_EQ(s.clips[i].clip->keyCount, obj->graph->set->clips[i].keyCount);
    }
    ASSERT_TRUE(s.skel());
    EXPECT_EQ(s.skel()->bones.size(), obj->graph->set->skeleton->bones.size());
}

