// The event-graph runtime on a real World (skipped without OU_GAME_DIR; run with absolute scratch XDG dirs): a graph
// "when Lara enters trigger X: hide Y" runs inside the tick (World::onScriptTick) when Lara walks into X.
#include "edit/Graphs.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <iostream>

using namespace ou;
namespace gg = game::graph;

namespace {

const char* gameDir() { return std::getenv("OU_GAME_DIR"); }

std::unique_ptr<game::World> world(const cdc::BigfileSet& bf, const std::string& unit) {
    auto w = std::make_unique<game::World>(game::UnitLoader([&bf](const std::string& n) { return game::loadUnitData(bf, n); }), unit,
                                           game::loadLaraAnims(bf), std::nullopt);
    w->script().setBigfile(&bf);
    w->enemies().setBigfile(&bf);
    w->tick({});
    return w;
}

// The first trigger volume of `unit` (by uid) that Lara is inside after being placed on the floor under its centre.
std::optional<std::pair<int32_t, glm::vec3>> enterableVolume(game::World& w, const std::string& unit) {
    std::vector<std::pair<int32_t, glm::vec3>> volumes;
    const auto it = std::ranges::find_if(w.units(), [&](const game::LoadedUnit& l) { return l.data.name == unit; });
    if (it == w.units().end()) return std::nullopt;
    const game::LoadedUnit* u = &*it;
    for (const auto& o : w.script().objects())
        if (o.kind == script::Kind::Volume && o.unit == unit && !o.inside) volumes.emplace_back(o.uid, o.pos - u->offset);
    std::ranges::sort(volumes, {}, &std::pair<int32_t, glm::vec3>::first);
    for (const auto& [uid, at] : volumes) {
        if (!w.placePlayer(unit, {at, 0})) continue;
        for (int i = 0; i < 3; ++i) w.tick({});
        if (const script::Object* o = w.script().find(uid); o && o->inside) return std::pair(uid, at);
    }
    return std::nullopt;
}

} // namespace

TEST(GraphReal, EnterTriggerHidesInstance) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const std::string unit = "l2_cliffclimb";
    std::optional<std::pair<int32_t, glm::vec3>> volume;
    int32_t target = 0;
    {
        auto probe = world(bf, unit);
        for (const auto& o : probe->script().objects()) // a visible scripted object that is not a trigger
            if (o.unit == unit && !o.hidden && (o.kind == script::Kind::Scripted || o.kind == script::Kind::Door) && (!target || o.uid < target)) target = o.uid;
        volume = enterableVolume(*probe, unit);
    }
    ASSERT_TRUE(volume) << "no trigger volume Lara can stand in";
    ASSERT_NE(target, 0);
    std::cerr << "trigger " << volume->first << " at " << volume->second.x << " " << volume->second.y << " " << volume->second.z
              << " (unit frame), target " << target << "\n";

    gg::Graph g{unit, {}, {}};
    g.nodes = {gg::makeNode(1, "event.enter"), gg::makeNode(2, "logic.once"), gg::makeNode(3, "action.hide"), gg::makeNode(4, "action.counter"),
               gg::makeNode(5, "cond.inside"), gg::makeNode(6, "logic.delay"), gg::makeNode(7, "action.setFlag")};
    g.nodes[0].params["uid"] = volume->first;
    g.nodes[2].params["uid"] = target;
    g.nodes[3].params["name"] = "entered";
    g.nodes[4].params["uid"] = volume->first;
    g.nodes[5].params["ticks"] = 10;
    g.nodes[6].params["name"] = "late";
    g.links = {{{1, "out"}, {2, "in"}}, {{2, "out"}, {3, "in"}}, {{3, "out"}, {4, "in"}}, {{1, "out"}, {5, "in"}}, {{5, "true"}, {6, "in"}}, {{6, "out"}, {7, "in"}}};
    g = gg::fromJson(gg::toJson(g)); // as a project stores it

    gg::GraphRuntime rt;
    rt.setGraphs({g});
    auto w = world(bf, unit);
    w->onScriptTick = [&rt](game::World& x) { rt.tick(x); };
    for (int i = 0; i < 5; ++i) w->tick({});
    EXPECT_FALSE(w->script().find(target)->hidden);
    EXPECT_EQ(rt.fired(unit, 1), 0u);
    ASSERT_TRUE(w->placePlayer(unit, {volume->second, 0}));
    int ticks = 0;
    while (!w->script().find(volume->first)->inside && ticks < 3) w->tick({}), ++ticks;
    ASSERT_TRUE(w->script().find(volume->first)->inside);
    EXPECT_TRUE(w->script().find(target)->hidden) << "hidden in the tick Lara entered";
    EXPECT_EQ(rt.fired(unit, 1), 1u);
    EXPECT_EQ(rt.fired(unit, 3), 1u);
    EXPECT_EQ(rt.counters().at("entered"), 1.0);
    EXPECT_FALSE(rt.flags().contains("late"));
    for (int i = 0; i < 9; ++i) w->tick({});
    EXPECT_FALSE(rt.flags().contains("late")) << "the delay is 10 ticks";
    w->tick({});
    EXPECT_TRUE(rt.flags().at("late"));
    EXPECT_FALSE(rt.trace().empty());

    // reloaded() carries the hook; a new World starts a new session (state cleared, the graph runs again)
    auto fresh = w->reloaded(unit, std::nullopt);
    EXPECT_TRUE(bool(fresh->onScriptTick));
    fresh->tick({});
    EXPECT_EQ(rt.fired(unit, 1), 0u);
    EXPECT_TRUE(rt.counters().empty());
    ASSERT_TRUE(fresh->script().find(target));
    EXPECT_FALSE(fresh->script().find(target)->hidden);
}
