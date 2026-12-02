// The editor core's services without a window: selection, command registry, notifications.
#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>

#include "editor/EditorContext.hpp"

using namespace ou::editor;
using ou::edit::Key;

namespace {
Key intro(int64_t uid) { return {"l2_cliffclimb", ou::edit::Kind::Intro, uid}; }
} // namespace

TEST(Selection, SelectToggleAndPrimary) {
    Selection s;
    int heard = 0;
    s.subscribe([&] { ++heard; });
    s.select(intro(1));
    s.toggle(intro(2));
    ASSERT_EQ(s.keys().size(), 2u);
    EXPECT_EQ(*s.primary(), intro(2));
    s.toggle(intro(2)); // out again: the previous one is primary
    EXPECT_FALSE(s.contains(intro(2)));
    EXPECT_EQ(*s.primary(), intro(1));
    s.select(intro(1)); // unchanged: no notification
    EXPECT_EQ(heard, 3);
    s.selectUnit("l2_cliffclimb");
    EXPECT_TRUE(s.keys().empty());
    EXPECT_EQ(s.unit(), "l2_cliffclimb");
    s.add(intro(5)); // instances replace the unit
    EXPECT_TRUE(s.unit().empty());
    s.clear();
    EXPECT_TRUE(s.empty());
    EXPECT_EQ(s.primary(), nullptr);
}

TEST(Selection, RangeFollowsTheShownOrderEitherWay) {
    const std::vector<Key> order{intro(10), intro(11), intro(12), intro(13), intro(14)};
    Selection s;
    s.select(intro(13));
    s.range(order, intro(11)); // upwards from the primary
    EXPECT_EQ(s.keys().size(), 3u);
    EXPECT_TRUE(s.contains(intro(12)));
    EXPECT_EQ(*s.primary(), intro(11));
    s.range(order, intro(14)); // from the new primary down, keeping what was selected
    EXPECT_EQ(s.keys().size(), 4u); // 11..14
    EXPECT_FALSE(s.contains(intro(10)));
    EXPECT_EQ(*s.primary(), intro(14));
    Selection t;
    t.range(order, intro(12)); // no primary: just the one
    EXPECT_EQ(t.keys(), std::vector<Key>{intro(12)});
}

TEST(Selection, RetainDropsGoneInstances) {
    Selection s;
    s.select(intro(1)), s.add(intro(2)), s.add(intro(3));
    s.retain([](const Key& k) { return k.id != 3; });
    EXPECT_EQ(s.keys(), (std::vector<Key>{intro(1), intro(2)}));
    EXPECT_EQ(*s.primary(), intro(2));
    EXPECT_FALSE(s.contains(intro(3)));
}

TEST(CommandRegistry, ExecutesOnlyWhenEnabled) {
    EditorContext ctx;
    CommandRegistry& r = ctx.commands;
    int runs = 0;
    r.add({"play.pause", "Pause", "Play", ImGuiKey_Pause, "", [](EditorContext& c) { return c.mode == Mode::Edit ? "Nothing is running." : ""; },
           [&](EditorContext&) { ++runs; }});
    EXPECT_EQ(r.execute("play.pause", ctx), "Nothing is running.");
    EXPECT_EQ(runs, 0);
    ctx.mode = Mode::Simulate;
    EXPECT_EQ(r.execute("play.pause", ctx), "");
    EXPECT_EQ(runs, 1);
    EXPECT_NE(r.execute("no.such", ctx), "");
    r.add({"play.pause", "Pause / Resume", "Play", ImGuiKey_Pause, "", {}, [&](EditorContext&) { runs += 10; }}); // same id: replaced
    EXPECT_EQ(r.all().size(), 1u);
    r.execute("play.pause", ctx);
    EXPECT_EQ(runs, 11);
}

TEST(CommandRegistry, PaletteMatchAndChordNames) {
    const Command c{"window.Log", "Log", "Window"};
    EXPECT_TRUE(CommandRegistry::matches(c, ""));
    EXPECT_TRUE(CommandRegistry::matches(c, "win log"));
    EXPECT_TRUE(CommandRegistry::matches(c, "LOG"));
    EXPECT_FALSE(CommandRegistry::matches(c, "log details"));
    EXPECT_EQ(CommandRegistry::chordName(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_P), "Ctrl+Shift+P");
    EXPECT_EQ(CommandRegistry::chordName(ImGuiKey_F12), "F12");
    EXPECT_EQ(CommandRegistry::chordName(ImGuiKey_None), "");
}

TEST(Notifications, ToastsExpireAndCap) {
    Notifications n;
    n.push(Notifications::Level::Warning, "delete: a script references this", 0.0); // already expired
    n.warn("kept");
    EXPECT_EQ(n.toasts(Notifications::now()).size(), 1u);
    for (int i = 0; i < 10; ++i) n.info("x" + std::to_string(i));
    EXPECT_EQ(n.toasts(Notifications::now()).size(), Notifications::kMax);
    EXPECT_EQ(n.toasts(Notifications::now()).back().text, "x9");
    n.status("saved", 10);
    EXPECT_EQ(n.status(Notifications::now()), "saved");
    EXPECT_EQ(n.status(Notifications::now() + 11), "");
}

TEST(EditorContext, UnsavedChangesAreNeverDiscardedSilently) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("ou-editor-core-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    EditorContext ctx;
    int ran = 0;
    ctx.confirmDiscard("closing", [&](EditorContext&) { ++ran; });
    EXPECT_EQ(ran, 1) << "no project: nothing to lose";
    ctx.project.emplace(ou::edit::Project::create(dir, "T", "/nonexistent-game"));
    ctx.confirmDiscard("closing", [&](EditorContext&) { ++ran; });
    EXPECT_EQ(ran, 2) << "clean project";
    ctx.history.push({"Move", {{"u", "intros", "1", nullptr, {{"position", {1, 2, 3}}}}}});
    ASSERT_TRUE(ctx.dirty());
    ctx.confirmDiscard("closing", [&](EditorContext&) { ++ran; });
    EXPECT_EQ(ran, 2) << "asked first";
    ASSERT_TRUE(ctx.prompt);
    auto cancel = *ctx.prompt;
    cancel.done(ctx, 2, ""); // Cancel
    EXPECT_EQ(ran, 2);
    cancel.done(ctx, 1, ""); // Discard
    EXPECT_EQ(ran, 3);
    ctx.project.reset();
    fs::remove_all(dir);
}
