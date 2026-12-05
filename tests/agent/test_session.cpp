// The agent CLI side (Chat.hpp, Session.hpp): the claude / generic adapters' command lines and event parsing, the child
// process (own process group, killed on Stop and on destruction), what environment reaches it, the saved chat.
#include <gtest/gtest.h>

#include <signal.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <thread>

#include "agent/Chat.hpp"
#include "agent/Session.hpp"

using namespace ou::agent;
using Json = nlohmann::json;

namespace {

Turn turn() {
    Turn t;
    t.text = "make it darker";
    t.mcpConfig = "/run/x/agent.mcp.json", t.briefing = "/run/x/agent.briefing.md", t.socket = "/run/x/agent.sock", t.token = "TOKENTOKEN";
    t.proxy = "/bin/ou-editor", t.cwd = "/tmp";
    return t;
}

bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

// Runs a generic-backend command to its end; the events it produced.
std::vector<Event> runToEnd(const Settings& s, const Turn& t, int seconds = 10) {
    SessionManager m;
    EXPECT_EQ(m.start(s, t), "");
    std::vector<Event> all;
    for (int i = 0; i < seconds * 100; ++i) {
        m.poll(all);
        if (!all.empty() && all.back().kind == Event::Kind::Exited) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return all;
}

} // namespace

TEST(AgentSpawn, ClaudeEditorOnlyUsesNoOwnToolsAndNeverPutsTheTokenInArguments) {
    Settings s;
    Spawn sp;
    ASSERT_EQ(buildSpawn(s, turn(), sp), "");
    EXPECT_EQ(sp.argv[0], "claude");
    EXPECT_TRUE(has(sp.argv, "--strict-mcp-config"));
    EXPECT_TRUE(has(sp.argv, "--input-format") && has(sp.argv, "--include-partial-messages"));
    EXPECT_TRUE(has(sp.argv, "--tools=")) << "none of Claude Code's own tools";
    EXPECT_TRUE(has(sp.argv, "--allowedTools=mcp__ou-editor"));
    EXPECT_TRUE(has(sp.argv, "/run/x/agent.mcp.json") && has(sp.argv, "--append-system-prompt-file"));
    for (const auto& a : sp.argv) EXPECT_EQ(a.find("TOKENTOKEN"), std::string::npos) << a;
    EXPECT_EQ(sp.env["OU_AGENT_TOKEN"], "TOKENTOKEN"); // the environment, not ps
    const Json in = Json::parse(sp.stdinData);
    EXPECT_EQ(in["type"], "user");
    EXPECT_EQ(in["message"]["content"][0]["text"], "make it darker");
}

TEST(AgentSpawn, FullAccessIsAnExplicitChoiceAndResumeContinuesTheConversation) {
    Settings s;
    s.fullAccess = true;
    Turn t = turn();
    t.resumeId = "sess-1";
    t.images.push_back({"image/png", "AAAA"});
    Spawn sp;
    ASSERT_EQ(buildSpawn(s, t, sp), "");
    EXPECT_FALSE(has(sp.argv, "--tools="));
    EXPECT_NE(std::find_if(sp.argv.begin(), sp.argv.end(), [](const std::string& a) { return a.find("Bash") != std::string::npos; }), sp.argv.end());
    EXPECT_TRUE(has(sp.argv, "--resume") && has(sp.argv, "sess-1"));
    EXPECT_EQ(Json::parse(sp.stdinData)["message"]["content"][1]["type"], "image");
}

TEST(AgentSpawn, OnlyListedEnvironmentNamesReachTheCli) {
    ::setenv("OU_TEST_SECRET_KEY", "hunter2", 1);
    ::setenv("OU_TEST_PASSED", "yes", 1);
    Settings s;
    s.passEnv = {"OU_TEST_PASSED", "bad name!"};
    Spawn sp;
    ASSERT_EQ(buildSpawn(s, turn(), sp), "");
    EXPECT_EQ(sp.env.count("OU_TEST_SECRET_KEY"), 0u);
    EXPECT_EQ(sp.env["OU_TEST_PASSED"], "yes");
    EXPECT_EQ(sp.env.count("bad name!"), 0u);
    EXPECT_TRUE(sp.env.count("PATH") && sp.env.count("HOME"));
}

TEST(AgentSpawn, GenericPlaceholdersAndStdin) {
    Settings s;
    s.backend = "generic", s.command = "mycli", s.args = {"exec", "--cfg", "{mcp_config}", "{prompt}"};
    Turn t = turn();
    t.briefingText = "BRIEF";
    Spawn sp;
    ASSERT_EQ(buildSpawn(s, t, sp), "");
    EXPECT_EQ(sp.argv[3], "/run/x/agent.mcp.json");
    EXPECT_EQ(sp.argv[4], "BRIEF\n\nmake it darker");
    EXPECT_TRUE(sp.stdinData.empty());
    s.args = {"-q"};
    t.resumeId = "again"; // not the first message: no briefing again
    ASSERT_EQ(buildSpawn(s, t, sp), "");
    EXPECT_EQ(sp.stdinData, "make it darker\n");
    s.command.clear();
    EXPECT_NE(buildSpawn(s, t, sp), "");
}

TEST(AgentSpawn, ArgumentSplitting) {
    EXPECT_EQ(splitArgs("a  b 'c d' \"e \\\"f\\\"\" ''"), (std::vector<std::string>{"a", "b", "c d", "e \"f\"", ""}));
    EXPECT_EQ(splitArgs(joinArgs({"x y", "z", "q\"r"})), (std::vector<std::string>{"x y", "z", "q\"r"}));
    EXPECT_TRUE(splitArgs("   ").empty());
}

TEST(AgentParse, ClaudeStreamJson) {
    std::vector<Event> ev;
    for (const char* l : {
             R"({"type":"system","subtype":"init","session_id":"s1","tools":[]})",
             R"({"type":"stream_event","event":{"type":"content_block_delta","index":0,"delta":{"type":"text_delta","text":"Hel"}}})",
             R"({"type":"assistant","message":{"content":[{"type":"text","text":"Hello"},{"type":"tool_use","id":"t1","name":"mcp__ou-editor__editor_step","input":{"step":{"do":"x"}}}]}})",
             R"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1","is_error":true,"content":[{"type":"text","text":"nope"},{"type":"image","source":{"type":"base64","media_type":"image/png","data":"QUJD"}}]}]}})",
             R"({"type":"result","subtype":"success","is_error":false,"result":"fin","session_id":"s1"})", "not json at all", ""})
        parseLine("claude", l, ev);
    using K = Event::Kind;
    ASSERT_EQ(ev.size(), 7u);
    EXPECT_EQ(ev[0].kind, K::SessionId); EXPECT_EQ(ev[0].text, "s1");
    EXPECT_EQ(ev[1].kind, K::TextDelta); EXPECT_EQ(ev[1].text, "Hel");
    EXPECT_EQ(ev[2].kind, K::Text); EXPECT_EQ(ev[2].text, "Hello");
    EXPECT_EQ(ev[3].kind, K::ToolUse); EXPECT_EQ(ev[3].name, "editor_step") << "the server prefix is dropped"; EXPECT_EQ(ev[3].input["step"]["do"], "x");
    EXPECT_EQ(ev[4].kind, K::ToolResult); EXPECT_TRUE(ev[4].isError); EXPECT_EQ(ev[4].text, "nope"); ASSERT_EQ(ev[4].images.size(), 1u); EXPECT_EQ(ev[4].images[0].base64, "QUJD");
    EXPECT_EQ(ev[5].kind, K::TurnDone); EXPECT_FALSE(ev[5].isError);
    EXPECT_EQ(ev[6].kind, K::Stderr) << "a stray line is shown, not lost";
}

TEST(AgentChatModel, StreamingFinishesWithTheFullTextAndToolsAreFoundById) {
    Chat c;
    c.appendAgentText("Hel"), c.appendAgentText("lo");
    ASSERT_EQ(c.items.size(), 1u);
    EXPECT_TRUE(c.items[0].streaming);
    c.finishAgentText("Hello there");
    EXPECT_EQ(c.items[0].text, "Hello there");
    EXPECT_FALSE(c.items[0].streaming);
    c.finishAgentText("a second message"); // not streaming: its own item
    EXPECT_EQ(c.items.size(), 2u);
    ChatItem t;
    t.kind = ChatItem::Kind::Tool, t.id = "t9";
    c.add(t);
    EXPECT_NE(c.tool("t9"), nullptr);
    EXPECT_EQ(c.tool("nope"), nullptr);
}

TEST(AgentChatModel, SavedAsTextOnlyAndBounded) {
    Chat c;
    c.sessionId = "s";
    c.add(ChatItem::Kind::User, "hi");
    ChatItem t;
    t.kind = ChatItem::Kind::Tool, t.tool = "editor_step", t.args = "{}", t.text = std::string(10000, 'x'), t.state = ChatItem::State::Ok;
    t.images.push_back({"image/png", "BIGBASE64"});
    c.add(t);
    for (int i = 0; i < 500; ++i) c.add(ChatItem::Kind::Note, "n" + std::to_string(i));
    const Json j = c.toJson();
    EXPECT_EQ(j["items"].size(), 400u);
    EXPECT_EQ(j.dump().find("BIGBASE64"), std::string::npos) << "no screenshots in the saved chat";
    Chat d;
    EXPECT_EQ(d.fromJson(j), "");
    EXPECT_EQ(d.items.size(), 400u);
    EXPECT_EQ(d.sessionId, "s");
    Chat e;
    e.add(ChatItem::Kind::Note, "keep");
    EXPECT_NE(e.fromJson(Json({{"version", 2}})), "");
    EXPECT_NE(e.fromJson(Json({{"version", 1}, {"items", Json::array({{{"kind", "weird"}, {"text", "x"}}})}})), "");
    EXPECT_EQ(e.items.size(), 1u) << "a bad file changes nothing";
    Chat big;
    ChatItem tool;
    tool.kind = ChatItem::Kind::Tool, tool.text = std::string(10000, 'y'), tool.state = ChatItem::State::Running;
    big.add(tool);
    const Json bj = big.toJson();
    EXPECT_LT(bj["items"][0]["text"].get<std::string>().size(), 4100u);
    EXPECT_EQ(bj["items"][0]["state"], "error") << "a call still running when saved did not finish";
}

TEST(AgentProcess, GenericCliGetsTheMessageOnStdinAndItsLinesComeBack) {
    Settings s;
    s.backend = "generic", s.command = "/bin/sh", s.args = {"-c", "cat; echo done; echo oops >&2; exit 0"};
    const auto ev = runToEnd(s, turn());
    std::string text, err;
    for (const auto& e : ev) {
        if (e.kind == Event::Kind::TextDelta) text += e.text;
        if (e.kind == Event::Kind::Stderr) err += e.text;
    }
    EXPECT_EQ(text, "make it darker\ndone\n");
    EXPECT_EQ(err, "oops");
    ASSERT_FALSE(ev.empty());
    EXPECT_EQ(ev.back().kind, Event::Kind::Exited);
    EXPECT_EQ(ev.back().code, 0);
}

TEST(AgentProcess, AMissingCommandIsStatus127WithAMessage) {
    Settings s;
    s.backend = "generic", s.command = "/nonexistent/agent-cli";
    const auto ev = runToEnd(s, turn());
    ASSERT_FALSE(ev.empty());
    EXPECT_EQ(ev.back().code, 127);
}

TEST(AgentProcess, StopEndsTheWholeProcessGroup) {
    Settings s;
    s.backend = "generic", s.command = "/bin/sh", s.args = {"-c", "sleep 300 & echo $! ; wait"};
    SessionManager m;
    ASSERT_EQ(m.start(s, turn()), "");
    std::vector<Event> ev;
    long child = 0;
    for (int i = 0; i < 300 && !child; ++i) {
        m.poll(ev);
        for (auto& e : ev)
            if (e.kind == Event::Kind::TextDelta) child = std::atol(e.text.c_str());
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    ASSERT_GT(child, 0);
    ASSERT_EQ(::kill(child, 0), 0) << "the grandchild runs";
    m.stop();
    bool exited = false;
    for (int i = 0; i < 400 && !exited; ++i) {
        m.poll(ev);
        for (auto& e : ev)
            if (e.kind == Event::Kind::Exited) {
                exited = true;
                EXPECT_TRUE(e.stopped);
            }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    EXPECT_TRUE(exited);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_NE(::kill(child, 0), 0) << "the grandchild died with the group";
}

TEST(AgentProcess, DestroyingTheManagerKillsTheChild) {
    long pid = 0;
    {
        Settings s;
        s.backend = "generic", s.command = "/bin/sh", s.args = {"-c", "sleep 300"};
        SessionManager m;
        ASSERT_EQ(m.start(s, turn()), "");
        pid = m.pid();
        ASSERT_GT(pid, 0);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_NE(::kill(pid, 0), 0);
}
