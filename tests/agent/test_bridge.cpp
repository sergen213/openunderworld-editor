// The bridge core: MCP over a real Unix socket with a token, permissions, per-turn limits, Stop, Pause.
#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include <sys/stat.h>
#include <unistd.h>

#include "agent/Bridge.hpp"
#include "agent/Image.hpp"
#include "agent/Mcp.hpp"
#include "agent/Socket.hpp"

using namespace ou::agent;

namespace {

ToolDef tool(const std::string& name, Class cls, std::function<ToolResult(Call&)> run = nullptr) {
    ToolDef t;
    t.name = name;
    t.classify = [cls, name](const Json&) { Classified c; c.cls = cls, c.describe = name + " call", c.grantKey = name; return c; };
    t.run = run ? run : [name](Call&) { return ToolResult::ok(name + " done"); };
    return t;
}

// Runs the main thread's part: pump() until `f` is ready.
template <class F> bool pumpUntil(Bridge& b, F&& ready, int ms = 3000) {
    for (int i = 0; i < ms / 2; ++i) {
        b.pump();
        if (ready()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

ToolResult call(Bridge& b, const std::string& name, Json args = Json::object()) {
    std::future<ToolResult> f;
    b.submit(name, std::move(args), f);
    EXPECT_TRUE(pumpUntil(b, [&] { return f.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }));
    return f.get();
}

struct Fixture {
    Bridge b;
    Fixture() {
        b.addTool(tool("read", Class::Read));
        b.addTool(tool("edit", Class::Mutate));
        b.addTool(tool("save", Class::Destructive));
        b.addTool(tool("raw", Class::Forbidden));
        b.hooks.ask = [this](const AskRequest& r, std::function<void(Answer)> answer) { asked.push_back(r.tool), pendingAnswer = std::move(answer); };
    }
    std::vector<std::string> asked;
    std::function<void(Answer)> pendingAnswer;
};

} // namespace

TEST(AgentPermission, ModesDecideByClass) {
    Grants g;
    EXPECT_EQ(decide(Mode::ReadOnly, Class::Read, g, "").kind, Verdict::Kind::Allow);
    EXPECT_EQ(decide(Mode::ReadOnly, Class::View, g, "").kind, Verdict::Kind::Allow);
    EXPECT_EQ(decide(Mode::ReadOnly, Class::Mutate, g, "").kind, Verdict::Kind::Deny);
    EXPECT_EQ(decide(Mode::ReadOnly, Class::Destructive, g, "x").kind, Verdict::Kind::Deny);
    EXPECT_EQ(decide(Mode::Ask, Class::Mutate, g, "").kind, Verdict::Kind::Ask);
    EXPECT_EQ(decide(Mode::Auto, Class::Mutate, g, "").kind, Verdict::Kind::Allow);
    EXPECT_EQ(decide(Mode::Auto, Class::Destructive, g, "save").kind, Verdict::Kind::Ask); // destructive still asks in Auto
    EXPECT_EQ(decide(Mode::Auto, Class::Forbidden, g, "").kind, Verdict::Kind::Deny);
    g.keys.insert("mutate");
    EXPECT_EQ(decide(Mode::Ask, Class::Mutate, g, "").kind, Verdict::Kind::Allow);
    EXPECT_EQ(decide(Mode::Ask, Class::Destructive, g, "save").kind, Verdict::Kind::Ask); // a chat grant for changes is not one for Save
    g.keys.insert("save");
    EXPECT_EQ(decide(Mode::Ask, Class::Destructive, g, "save").kind, Verdict::Kind::Allow);
}

TEST(AgentBridge, AskModeWaitsForTheUsersAnswer) {
    Fixture f;
    f.b.setMode(Mode::Ask);
    std::future<ToolResult> fut;
    f.b.submit("edit", Json::object(), fut);
    for (int i = 0; i < 10; ++i) f.b.pump();
    ASSERT_EQ(f.asked.size(), 1u);
    EXPECT_EQ(fut.wait_for(std::chrono::seconds(0)), std::future_status::timeout); // nothing ran yet
    f.pendingAnswer(Answer::AllowOnce);
    f.b.pump();
    ASSERT_EQ(fut.wait_for(std::chrono::seconds(0)), std::future_status::ready);
    EXPECT_FALSE(fut.get().isError);
    // the next change asks again; "for this chat" does not
    f.b.submit("edit", Json::object(), fut);
    f.b.pump();
    ASSERT_EQ(f.asked.size(), 2u);
    f.pendingAnswer(Answer::AllowChat);
    f.b.pump();
    EXPECT_FALSE(fut.get().isError);
    EXPECT_FALSE(call(f.b, "edit").isError);
    EXPECT_EQ(f.asked.size(), 2u); // no third question
    // ... but Save still asks
    f.b.submit("save", Json::object(), fut);
    f.b.pump();
    EXPECT_EQ(f.asked.size(), 3u);
    f.pendingAnswer(Answer::Deny);
    f.b.pump();
    const ToolResult denied = fut.get();
    EXPECT_TRUE(denied.isError);
    EXPECT_NE(denied.content[0].text.find("denied"), std::string::npos);
    EXPECT_EQ(f.b.transcript().back().status, CallRecord::Status::Denied);
}

TEST(AgentBridge, ReadOnlyRefusesChangesButNotLooking) {
    Fixture f;
    f.b.setMode(Mode::ReadOnly);
    EXPECT_FALSE(call(f.b, "read").isError);
    const ToolResult r = call(f.b, "edit");
    EXPECT_TRUE(r.isError);
    EXPECT_NE(r.content[0].text.find("Read only"), std::string::npos);
    EXPECT_TRUE(f.asked.empty());
    EXPECT_TRUE(call(f.b, "raw").isError);
    EXPECT_TRUE(call(f.b, "nope").isError);
}

TEST(AgentBridge, AutoAppliesChangesAndStillAsksForDestructiveOnes) {
    Fixture f;
    f.b.setMode(Mode::Auto);
    EXPECT_FALSE(call(f.b, "edit").isError);
    EXPECT_TRUE(f.asked.empty());
    std::future<ToolResult> fut;
    f.b.submit("save", Json::object(), fut);
    f.b.pump();
    EXPECT_EQ(f.asked, std::vector<std::string>{"save"});
}

TEST(AgentBridge, TurnLimitsAreEnforcedAndANewTurnResetsThem) {
    Fixture f;
    f.b.setMode(Mode::Auto);
    f.b.limits.maxCallsPerTurn = 4, f.b.limits.maxMutationsPerTurn = 2;
    f.b.beginTurn("do things");
    EXPECT_FALSE(call(f.b, "edit").isError);
    EXPECT_FALSE(call(f.b, "edit").isError);
    const ToolResult third = call(f.b, "edit");
    EXPECT_TRUE(third.isError);
    EXPECT_NE(third.content[0].text.find("limit"), std::string::npos);
    EXPECT_FALSE(call(f.b, "read").isError); // looking is not a change (3 calls so far: a refused one is not counted)
    EXPECT_FALSE(call(f.b, "read").isError);
    EXPECT_TRUE(call(f.b, "read").isError);  // the 5th call would pass maxCallsPerTurn 4
    f.b.beginTurn("more");
    EXPECT_FALSE(call(f.b, "edit").isError);
}

TEST(AgentBridge, StopCancelsQueuedAndRunningCallsAndRefusesTheRestOfTheTurn) {
    Fixture f;
    f.b.setMode(Mode::Auto);
    int ran = 0;
    f.b.addTool(tool("slow", Class::Read, [&ran](Call& c) { ++ran; return c.frames < 1000000 ? ToolResult::wait() : ToolResult::ok("late"); }));
    bool stopped = false;
    f.b.hooks.stopped = [&] { stopped = true; };
    std::future<ToolResult> a, b2;
    f.b.submit("slow", Json::object(), a);
    f.b.submit("read", Json::object(), b2);
    for (int i = 0; i < 5; ++i) f.b.pump();
    EXPECT_GT(ran, 1);
    f.b.cancel("stopped by the user");
    EXPECT_TRUE(stopped);
    EXPECT_TRUE(a.get().isError);
    EXPECT_TRUE(b2.get().isError);
    EXPECT_TRUE(call(f.b, "read").isError); // the rest of the turn
    f.b.beginTurn("go on");
    EXPECT_FALSE(call(f.b, "read").isError); // a new user message continues
}

TEST(AgentBridge, PauseHoldsTheNextCall) {
    Fixture f;
    f.b.setMode(Mode::Auto);
    f.b.setPaused(true);
    std::future<ToolResult> fut;
    f.b.submit("read", Json::object(), fut);
    for (int i = 0; i < 20; ++i) f.b.pump();
    EXPECT_EQ(fut.wait_for(std::chrono::seconds(0)), std::future_status::timeout);
    f.b.setPaused(false);
    f.b.pump();
    EXPECT_FALSE(fut.get().isError);
}

TEST(AgentBridge, ASlowToolSpansFramesAndOnlyOneRunsAtATime) {
    Fixture f;
    f.b.setMode(Mode::Auto);
    int active = 0, most = 0;
    f.b.addTool(tool("slow", Class::Mutate, [&](Call& c) {
        if (c.frames == 0) ++active, most = std::max(most, active);
        if (c.frames < 3) return ToolResult::wait();
        --active;
        return ToolResult::ok("slow ok");
    }));
    std::future<ToolResult> a, b2;
    f.b.submit("slow", Json::object(), a);
    f.b.submit("slow", Json::object(), b2);
    for (int i = 0; i < 30; ++i) f.b.pump();
    EXPECT_FALSE(a.get().isError);
    EXPECT_FALSE(b2.get().isError);
    EXPECT_EQ(most, 1);
}

TEST(AgentBridge, ARefusedCallNeverRuns) {
    Fixture f;
    bool ran = false;
    ToolDef t = tool("strict", Class::Read, [&](Call&) { ran = true; return ToolResult::ok("x"); });
    t.classify = [](const Json&) { Classified c; c.refuse = "bad arguments"; return c; };
    f.b.addTool(t);
    const ToolResult r = call(f.b, "strict");
    EXPECT_TRUE(r.isError);
    EXPECT_FALSE(ran);
}

TEST(AgentTurn, LabelIsTheFirstWordsOfTheMessage) {
    EXPECT_EQ(Bridge::labelOf("Make the cave room  a lot\nbrighter please and then some"), "Agent: Make the cave room a lot");
    EXPECT_EQ(Bridge::labelOf(""), "Agent: (no message)");
    EXPECT_LE(Bridge::labelOf(std::string(500, 'x')).size(), 60u);
}

// ------------------------------------------------------------------------------------------------ transport + MCP

namespace {
struct Client {
    int fd = -1;
    std::unique_ptr<LineReader> in;
    ~Client() { if (fd >= 0) ::close(fd); }
    bool open(const Bridge::Session& s, const std::string& token, std::string* err = nullptr) {
        std::string e;
        fd = connectAndAuth(s.socketPath, token, e);
        if (err) *err = e;
        if (fd >= 0) in = std::make_unique<LineReader>(fd);
        return fd >= 0;
    }
    Json rpc(const Json& msg, Bridge* pumped = nullptr) {
        writeAll(fd, msg.dump() + "\n");
        std::string line;
        // the main thread's part runs on this thread between polls
        for (int i = 0; i < 1500; ++i) {
            if (pumped) pumped->pump();
            if (in->readLine(line, 1 << 24, 2)) return Json::parse(line);
        }
        return Json();
    }
};
} // namespace

TEST(AgentSocket, OnlyTheTokenGetsIn_SocketIsPrivate) {
    Fixture f;
    Bridge::Session s;
    const std::string dir = "/tmp/ou-agent-test-" + std::to_string(::getpid());
    ::mkdir(dir.c_str(), 0700);
    ASSERT_EQ(f.b.start(s, dir), "");
    struct stat st{};
    ASSERT_EQ(::stat(s.socketPath.c_str(), &st), 0);
    EXPECT_TRUE(S_ISSOCK(st.st_mode));
    EXPECT_EQ(st.st_mode & 0777, 0600u);
    ASSERT_EQ(::stat((dir + "/ou-editor").c_str(), &st), 0);
    EXPECT_EQ(st.st_mode & 0777, 0700u);
    EXPECT_EQ(s.token.size(), 64u);
    {
        Client bad;
        std::string err;
        EXPECT_FALSE(bad.open(s, std::string(64, '0'), &err));
        EXPECT_NE(err, "");
        Client noHello;
        std::string e2;
        const int fd = connectAndAuth(s.socketPath, "", e2); // empty token
        EXPECT_LT(fd, 0);
    }
    Client good;
    ASSERT_TRUE(good.open(s, s.token));
    EXPECT_GE(f.b.listener().refused(), 2);
    f.b.stop();
    EXPECT_NE(::stat(s.socketPath.c_str(), &st), 0); // the socket file is gone with the session
    ::rmdir((dir + "/ou-editor").c_str());
    ::rmdir(dir.c_str());
}

TEST(AgentSocket, McpHandshakeListAndCall) {
    Fixture f;
    f.b.setMode(Mode::Auto);
    f.b.instructions = "be careful";
    f.b.resources.push_back({"ou-editor://reference", "ref", "a document", "text/markdown", [] { return std::string("# hello"); }});
    Bridge::Session s;
    const std::string dir = "/tmp/ou-agent-test2-" + std::to_string(::getpid());
    ::mkdir(dir.c_str(), 0700);
    ASSERT_EQ(f.b.start(s, dir), "");
    Client c;
    ASSERT_TRUE(c.open(s, s.token));
    const Json init = c.rpc({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"}, {"params", {{"protocolVersion", "2025-03-26"}, {"capabilities", Json::object()}, {"clientInfo", {{"name", "t"}, {"version", "1"}}}}}});
    EXPECT_EQ(init["result"]["protocolVersion"], "2025-03-26");
    EXPECT_EQ(init["result"]["serverInfo"]["name"], "ou-editor");
    EXPECT_EQ(init["result"]["instructions"], "be careful");
    EXPECT_TRUE(init["result"]["capabilities"].contains("tools"));
    writeAll(c.fd, R"({"jsonrpc":"2.0","method":"notifications/initialized"})" "\n");
    const Json list = c.rpc({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"}});
    ASSERT_TRUE(list["result"]["tools"].is_array());
    EXPECT_EQ(list["result"]["tools"].size(), 4u);
    EXPECT_TRUE(list["result"]["tools"][0].contains("inputSchema"));
    const Json res = c.rpc({{"jsonrpc", "2.0"}, {"id", 3}, {"method", "tools/call"}, {"params", {{"name", "edit"}, {"arguments", Json::object()}}}}, &f.b);
    ASSERT_TRUE(res.contains("result")) << res.dump();
    EXPECT_EQ(res["result"]["isError"], false);
    EXPECT_EQ(res["result"]["content"][0]["text"], "edit done");
    EXPECT_TRUE(init["result"]["capabilities"].contains("resources"));
    const Json rl = c.rpc({{"jsonrpc", "2.0"}, {"id", 6}, {"method", "resources/list"}});
    ASSERT_EQ(rl["result"]["resources"].size(), 1u);
    EXPECT_EQ(rl["result"]["resources"][0]["uri"], "ou-editor://reference");
    const Json rr = c.rpc({{"jsonrpc", "2.0"}, {"id", 7}, {"method", "resources/read"}, {"params", {{"uri", "ou-editor://reference"}}}});
    EXPECT_EQ(rr["result"]["contents"][0]["text"], "# hello");
    EXPECT_EQ(c.rpc({{"jsonrpc", "2.0"}, {"id", 8}, {"method", "resources/read"}, {"params", {{"uri", "file:///etc/passwd"}}}})["error"]["code"], -32002);
    const Json unknown = c.rpc({{"jsonrpc", "2.0"}, {"id", 4}, {"method", "bogus"}});
    EXPECT_EQ(unknown["error"]["code"], -32601);
    EXPECT_EQ(c.rpc({{"jsonrpc", "2.0"}, {"id", 5}, {"method", "ping"}})["result"], Json::object());
    f.b.stop();
    ::rmdir((dir + "/ou-editor").c_str());
    ::rmdir(dir.c_str());
}

TEST(AgentSocket, AnImageComesBackAsAnMcpImage) {
    Fixture f;
    f.b.setMode(Mode::Auto);
    f.b.addTool(tool("shot", Class::Read, [](Call&) {
        Rgb img;
        img.w = 4, img.h = 2, img.px.assign(24, 200);
        ToolResult r;
        r.content.push_back({Content::Kind::Image, {}, base64(encodePng(img)), "image/png"});
        return r;
    }));
    Bridge::Session s;
    const std::string dir = "/tmp/ou-agent-test3-" + std::to_string(::getpid());
    ::mkdir(dir.c_str(), 0700);
    ASSERT_EQ(f.b.start(s, dir), "");
    Client c;
    ASSERT_TRUE(c.open(s, s.token));
    const Json res = c.rpc({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "shot"}}}}, &f.b);
    ASSERT_TRUE(res.contains("result")) << res.dump();
    EXPECT_EQ(res["result"]["content"][0]["type"], "image");
    EXPECT_EQ(res["result"]["content"][0]["mimeType"], "image/png");
    EXPECT_EQ(res["result"]["content"][0]["data"].get<std::string>().substr(0, 8), "iVBORw0K"); // a PNG
    f.b.stop();
    ::rmdir((dir + "/ou-editor").c_str());
    ::rmdir(dir.c_str());
}

TEST(AgentSocket, EndingTheSessionEndsCallsInFlight) {
    Fixture f;
    f.b.setMode(Mode::Auto);
    f.b.setPaused(true);
    Bridge::Session s;
    const std::string dir = "/tmp/ou-agent-test4-" + std::to_string(::getpid());
    ::mkdir(dir.c_str(), 0700);
    ASSERT_EQ(f.b.start(s, dir), "");
    Client c;
    ASSERT_TRUE(c.open(s, s.token));
    writeAll(c.fd, (Json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"}, {"params", {{"name", "read"}}}}.dump() + "\n"));
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    f.b.stop(); // must not hang on the waiting call
    SUCCEED();
    ::rmdir((dir + "/ou-editor").c_str());
    ::rmdir(dir.c_str());
}

TEST(AgentImage, CropFitAndPng) {
    Rgb img;
    img.w = 8, img.h = 4, img.px.resize(8 * 4 * 3);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 8; ++x) img.px[size_t(y * 8 + x) * 3] = static_cast<unsigned char>(x * 30);
    const Rgb c = crop(img, {2, 1, 4, 2});
    EXPECT_EQ(c.w, 4);
    EXPECT_EQ(c.h, 2);
    EXPECT_EQ(c.px[0], 60);
    EXPECT_EQ(crop(img, {100, 100, 5, 5}).w, 8); // outside: the whole image
    const Rgb s = fit(img, 4);
    EXPECT_EQ(s.w, 4);
    EXPECT_EQ(s.h, 2);
    EXPECT_EQ(fit(img, 64).w, 8); // never up
    const std::string png = encodePng(img);
    EXPECT_EQ(png.substr(1, 3), "PNG");
    EXPECT_EQ(base64("Man"), "TWFu");
    EXPECT_EQ(base64("Ma"), "TWE=");
    const std::string ppm = "P6\n2 1\n255\n" + std::string("\x01\x02\x03\x04\x05\x06", 6);
    Rgb p;
    EXPECT_EQ(parsePpm(ppm, p), "");
    EXPECT_EQ(p.px[5], 6);
    EXPECT_NE(parsePpm("P6\n2 1\n255\n\x01", p), "");
}
