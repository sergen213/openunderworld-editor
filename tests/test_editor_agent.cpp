// What the agent may do through the editor's own commands, steps and probes (src/editor/AgentTools.cpp).
#include <gtest/gtest.h>

#include "agent/ProjectFs.hpp"
#include "editor/Agent.hpp"
#include "editor/EditorTest.hpp"
#include "editor/TestModule.hpp"

using namespace ou::editor;
using ou::agent::Class;
using Json = nlohmann::json;

TEST(AgentClasses, CommandsAreClassifiedConservatively) {
    EXPECT_EQ(commandClass("file.save"), Class::Destructive);
    EXPECT_EQ(commandClass("file.save-all"), Class::Destructive);
    EXPECT_EQ(commandClass("file.close-project"), Class::Destructive);
    EXPECT_EQ(commandClass("file.open-project"), Class::Destructive);
    EXPECT_EQ(commandClass("file.exit"), Class::Destructive);
    EXPECT_EQ(commandClass("file.show-folder"), Class::Forbidden);
    EXPECT_EQ(commandClass("agent.session-stop"), Class::Forbidden); // the agent does not run its own controls
    EXPECT_EQ(commandClass("edit.delete"), Class::Mutate);           // instance deletion is one undo
    EXPECT_EQ(commandClass("edit.duplicate"), Class::Mutate);
    EXPECT_EQ(commandClass("edit.undo"), Class::Mutate);
    EXPECT_EQ(commandClass("view.frame-all"), Class::View);
    EXPECT_EQ(commandClass("view.bookmark-store-1"), Class::Mutate);
    EXPECT_EQ(commandClass("view.bookmark-recall-1"), Class::View);
    EXPECT_EQ(commandClass("play.simulate"), Class::View);
    EXPECT_EQ(commandClass("play.stop-keep"), Class::Mutate);
    EXPECT_EQ(commandClass("something.new"), Class::Mutate); // unknown = a change
}

TEST(AgentClasses, StepsCannotBypassThePermissionModel) {
    for (const char* d : {"key", "mouse", "command", "prompt", "screenshot", "crash", "quit-event", "content-write"})
        EXPECT_EQ(stepClass({{"do", d}}), Class::Forbidden) << d;
    for (const char* d : {"save-project", "close-project", "open-project", "new-project", "revert-level", "content-delete"})
        EXPECT_EQ(stepClass({{"do", d}}), Class::Destructive) << d;
    EXPECT_EQ(stepClass({{"do", "set-transform"}}), Class::Mutate);
    EXPECT_EQ(stepClass({{"do", "create"}}), Class::Mutate);
    EXPECT_EQ(stepClass({{"do", "select-key"}}), Class::View);
    EXPECT_EQ(stepClass({{"do", "set-camera"}}), Class::View);
    for (const char* d : {"anim-subject", "anim-clip", "anim-time", "anim-play", "anim-mark", "anim-set", "anim-edit-select", "game-stop", "game-wait"})
        EXPECT_EQ(stepClass({{"do", d}}), Class::View) << d;
    for (const char* d : {"anim-edit-op", "anim-edit-value", "anim-import", "anim-export"}) EXPECT_EQ(stepClass({{"do", d}}), Class::Mutate) << d;
    for (const char* d : {"share-install", "share-import", "share-active"}) EXPECT_EQ(stepClass({{"do", d}}), Class::Destructive) << d;
    EXPECT_EQ(stepClass({{"do", "game-args"}}), Class::Forbidden);
    EXPECT_EQ(stepClass({{"do", "stop"}}), Class::View);
    EXPECT_EQ(stepClass({{"do", "stop"}, {"keep", true}}), Class::Mutate);
    EXPECT_EQ(stepClass({{"do", "level-variant"}, {"remove", "x"}}), Class::Destructive);
}

TEST(AgentClasses, ProbesCannotReadFilesByPath) {
    EXPECT_NE(probeProblem("content.ppm|/etc/passwd|1,2,3|4"), "");
    EXPECT_NE(probeProblem("image.mean:/home/x/a.ppm"), "");
    EXPECT_NE(probeProblem("levelfile:../../etc/passwd:/x"), "");
    EXPECT_NE(probeProblem("levelfile:.git/config:/x"), "");
    EXPECT_EQ(probeProblem("levelfile:levels/l1.json:/intros"), "");
    EXPECT_NE(probeProblem("prefs:/agent/mode"), "");
    EXPECT_EQ(probeProblem("selection.count"), "");
}
