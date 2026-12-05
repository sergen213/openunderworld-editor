// The harness adapters (Harness*.cpp): each CLI's command line (bridge hand-over, tool scope, resume, model, no token in
// argv) and its output parser against RECORDED real transcripts (tests/agent/transcripts/<id>.jsonl, taken from the real
// CLIs with OU_AGENT_TRANSCRIPT and pruned of usage / signature noise).
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>

#include "agent/Harness.hpp"
#include "agent/Image.hpp"

using namespace ou::agent;
using Json = nlohmann::json;
namespace fs = std::filesystem;

namespace {

bool has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
size_t at(const std::vector<std::string>& v, const std::string& s) { return size_t(std::find(v.begin(), v.end(), s) - v.begin()); }

struct Fx {
    fs::path dir;
    Turn t;
    Fx() {
        dir = fs::temp_directory_path() / ("ou-harness-test-" + std::to_string(::getpid()));
        fs::create_directories(dir);
        t.text = "make it darker";
        t.mcpConfig = dir / "agent.mcp.json", t.briefing = dir / "agent.briefing.md", t.socket = dir / "agent.sock", t.token = "TOKENTOKEN";
        t.proxy = "/bin/ou-editor", t.cwd = "/tmp/project";
        t.briefingText = "BRIEFING";
        std::ofstream(t.mcpConfig) << R"({"mcpServers":{"ou-editor":{"command":"/bin/ou-editor","env":{"OU_AGENT_TOKEN":"TOKENTOKEN"}}}})";
    }
    ~Fx() { std::error_code ec; fs::remove_all(dir, ec); }
    Spawn spawn(const std::string& backend, Settings s = {}) {
        s.backend = backend;
        s.command = findHarness(backend)->command[0] ? findHarness(backend)->command : "cli";
        Spawn sp;
        EXPECT_EQ(buildSpawn(s, t, sp), "");
        return sp;
    }
};

std::vector<Event> parseTranscript(const std::string& id) {
    const fs::path f = fs::path(__FILE__).parent_path() / "transcripts" / (id + ".jsonl");
    std::ifstream in(f);
    EXPECT_TRUE(in.good()) << f;
    std::vector<Event> out;
    for (std::string line; std::getline(in, line);) parseLine(id, line, out);
    return out;
}

} // namespace

TEST(Harness, EveryHarnessIsRegisteredOnceWithABuilderAndAParser) {
    std::vector<std::string> ids;
    for (const Harness* h : harnesses()) {
        ASSERT_TRUE(h->build && h->parse) << h->id;
        ids.push_back(h->id);
    }
    for (const char* id : {"claude", "omp", "pi", "codex", "generic", "mock"}) EXPECT_TRUE(has(ids, id)) << id;
    EXPECT_EQ(std::set<std::string>(ids.begin(), ids.end()).size(), ids.size());
    Spawn sp;
    Settings s;
    s.backend = "nope", s.command = "x";
    EXPECT_NE(buildSpawn(s, Turn{}, sp), "");
}

TEST(HarnessOmp, BridgeGoesInAScratchFolderAndTheUsersConfigIsLeftAlone) {
    Fx r;
    const Spawn sp = r.spawn("omp");
    EXPECT_EQ(sp.argv[0], "omp");
    EXPECT_TRUE(has(sp.argv, "--mode") && has(sp.argv, "json") && has(sp.argv, "-p"));
    EXPECT_EQ(sp.argv[at(sp.argv, "--only-mcp") + 1], "ou-editor");
    const fs::path d = r.t.mcpConfig.string() + ".d";
    EXPECT_EQ(sp.cwd, d) << "omp reads .mcp.json from its working directory";
    EXPECT_TRUE(fs::exists(d / ".mcp.json"));
    std::ifstream y(d / "omp.yml");
    std::string yml((std::istreambuf_iterator<char>(y)), {});
    EXPECT_NE(yml.find("commands: false"), std::string::npos) << "the editor's tools are plain tool calls";
    EXPECT_TRUE(has(sp.argv, "--tools") && sp.argv[at(sp.argv, "--tools") + 1].empty()) << "Editor tools only: none of omp's own tools";
    EXPECT_EQ(sp.argv.back(), "make it darker");
    EXPECT_EQ(sp.argv[sp.argv.size() - 2], "--") << "a message that starts with '-' is not an option";
    for (const auto& a : sp.argv) EXPECT_EQ(a.find("TOKENTOKEN"), std::string::npos) << a;
    EXPECT_TRUE(sp.stdinData.empty());
}

TEST(HarnessOmp, FullAccessModelResumeAndImages) {
    Fx r;
    r.t.resumeId = "sess-1";
    r.t.images.push_back({"image/png", base64("PNGDATA")});
    Settings s;
    s.fullAccess = true, s.model = "opus";
    const Spawn sp = r.spawn("omp", s);
    EXPECT_FALSE(has(sp.argv, "--tools"));
    EXPECT_EQ(sp.argv[at(sp.argv, "--model") + 1], "opus");
    EXPECT_EQ(sp.argv[at(sp.argv, "--resume") + 1], "sess-1");
    EXPECT_EQ(sp.argv[at(sp.argv, "--add-dir") + 1], "/tmp/project");
    const std::string img = sp.argv[sp.argv.size() - 2];
    ASSERT_EQ(img.rfind("@", 0), 0u);
    std::ifstream f(img.substr(1), std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(f)), {});
    EXPECT_EQ(bytes, "PNGDATA");
}

TEST(HarnessPi, McpConfigFlagToolScopeAndSessions) {
    Fx r;
    r.t.resumeId = "sess-2";
    Settings s;
    s.model = "anthropic/claude-sonnet:high";
    const Spawn sp = r.spawn("pi", s);
    EXPECT_EQ(sp.argv[at(sp.argv, "--mcp-config") + 1], r.t.mcpConfig.string());
    EXPECT_TRUE(has(sp.argv, "--no-builtin-tools"));
    EXPECT_EQ(sp.argv[at(sp.argv, "--session") + 1], "sess-2");
    EXPECT_EQ(sp.argv[at(sp.argv, "--model") + 1], "anthropic/claude-sonnet:high");
    EXPECT_EQ(sp.cwd, "/tmp/project");
    for (const auto& a : sp.argv) EXPECT_EQ(a.find("TOKENTOKEN"), std::string::npos) << a;
    Settings full;
    full.fullAccess = true;
    EXPECT_FALSE(has(r.spawn("pi", full).argv, "--no-builtin-tools"));
}

TEST(HarnessCodex, OverridesForThisRunOnlyTokenOnlyByEnvironmentName) {
    Fx r;
    const Spawn sp = r.spawn("codex");
    EXPECT_EQ(sp.argv[1], "exec");
    EXPECT_TRUE(has(sp.argv, "--json"));
    EXPECT_EQ(sp.argv[at(sp.argv, "-s") + 1], "read-only");
    std::string cfg;
    for (const auto& a : sp.argv) cfg += a + "\n";
    EXPECT_NE(cfg.find("mcp_servers.ou-editor.command=\"/bin/ou-editor\""), std::string::npos);
    EXPECT_NE(cfg.find("env_vars=[\"OU_AGENT_SOCKET\",\"OU_AGENT_TOKEN\"]"), std::string::npos);
    EXPECT_EQ(cfg.find("TOKENTOKEN"), std::string::npos);
    EXPECT_EQ(sp.env.at("OU_AGENT_TOKEN"), "TOKENTOKEN");
    EXPECT_NE(sp.argv.back().find("BRIEFING"), std::string::npos) << "no system-prompt flag: the briefing starts the first message";
    EXPECT_NE(sp.argv.back().find("make it darker"), std::string::npos);

    r.t.resumeId = "thread-9";
    Settings s;
    s.fullAccess = true, s.model = "gpt-x";
    const Spawn again = r.spawn("codex", s);
    EXPECT_EQ(again.argv[at(again.argv, "resume") + 1], "thread-9");
    EXPECT_EQ(again.argv[at(again.argv, "-s") + 1], "workspace-write");
    EXPECT_EQ(again.argv[at(again.argv, "-m") + 1], "gpt-x");
    EXPECT_EQ(again.argv.back(), "make it darker") << "the briefing is for the first message only";
}

TEST(HarnessParse, RecordedTranscriptsGiveTheSameShapeForEveryCli) {
    for (const char* id : {"claude", "omp", "pi", "codex"}) {
        SCOPED_TRACE(id);
        const std::vector<Event> ev = parseTranscript(id);
        using K = Event::Kind;
        auto count = [&](K k) { return std::count_if(ev.begin(), ev.end(), [&](const Event& e) { return e.kind == k; }); };
        EXPECT_GE(count(K::SessionId), 1);
        EXPECT_GE(count(K::TurnDone), 1);
        EXPECT_EQ(count(K::Stderr), 0) << "every recorded line is understood";
        EXPECT_EQ(count(K::Error), 0);
        ASSERT_GE(count(K::ToolUse), 1);
        bool sawState = false, sawImage = false;
        for (const Event& u : ev) {
            if (u.kind != K::ToolUse) continue;
            EXPECT_FALSE(u.name.empty());
            EXPECT_EQ(u.name.rfind("mcp__", 0), std::string::npos) << u.name << ": the server prefix is stripped";
            EXPECT_TRUE(u.input.is_object());
            const auto r = std::find_if(ev.begin(), ev.end(), [&](const Event& e) { return e.kind == K::ToolResult && e.id == u.id; });
            ASSERT_NE(r, ev.end()) << "tool " << u.name << " has a result";
            EXPECT_FALSE(r->text.empty() && r->images.empty());
            sawState |= u.name == "editor_describe_state";
            sawImage |= !r->images.empty();
        }
        EXPECT_TRUE(sawState);
        EXPECT_TRUE(std::any_of(ev.begin(), ev.end(), [](const Event& e) { return e.kind == K::Text && !e.text.empty(); })) << "the final answer";
    }
}

TEST(HarnessParse, CodexEmbeddedImageResultAndFailuresAndProxyUnwrap) {
    std::vector<Event> ev;
    parseLine("codex", R"({"type":"item.completed","item":{"id":"i","type":"mcp_tool_call","status":"completed","result":{"content":[{"type":"text","text":"{\"content\":[{\"type\":\"text\",\"text\":\"Viewport\"},{\"type\":\"image\",\"data\":\"QUJD\",\"mimeType\":\"image/png\"}]}"}]}}})", ev);
    ASSERT_EQ(ev.size(), 1u);
    EXPECT_EQ(ev[0].text, "Viewport");
    ASSERT_EQ(ev[0].images.size(), 1u);
    EXPECT_EQ(ev[0].images[0].base64, "QUJD");
    ev.clear();
    parseLine("codex", R"({"type":"item.completed","item":{"id":"i","type":"mcp_tool_call","status":"failed","error":{"message":"boom"},"result":null}})", ev);
    ASSERT_EQ(ev.size(), 1u);
    EXPECT_TRUE(ev[0].isError);
    EXPECT_EQ(ev[0].text, "boom");
    ev.clear();
    parseLine("codex", R"({"type":"turn.failed","error":{"message":"no credits"}})", ev);
    ASSERT_EQ(ev.size(), 2u);
    EXPECT_EQ(ev[0].kind, Event::Kind::Error);
    EXPECT_EQ(ev[0].text, "no credits");
    EXPECT_EQ(ev[1].kind, Event::Kind::TurnDone);
    ev.clear();
    // pi: the MCP proxy tool carries the real tool name in its arguments; the inner call is not a second card
    parseLine("pi", R"({"type":"tool_execution_start","toolCallId":"a","toolName":"mcp__ou_editor","args":{"tool":"editor_step","args":{"step":{"do":"wait-frames"}}}})", ev);
    parseLine("pi", R"({"type":"tool_execution_start","toolCallId":"a/1","toolName":"mcp__ou_editor__editor_step","args":{},"parentToolCallId":"a"})", ev);
    ASSERT_EQ(ev.size(), 1u);
    EXPECT_EQ(ev[0].name, "editor_step");
    EXPECT_EQ(ev[0].input["step"]["do"], "wait-frames");
    ev.clear();
    parseLine("omp", R"({"type":"message_end","message":{"role":"assistant","content":[],"stopReason":"error","errorMessage":"401 unauthorized"}})", ev);
    ASSERT_EQ(ev.size(), 1u);
    EXPECT_EQ(ev[0].kind, Event::Kind::Error);
    EXPECT_EQ(ev[0].text, "401 unauthorized");
}

TEST(HarnessDetect, MissingCommandAndLoginProbe) {
    const HarnessStatus none = detectHarness(*findHarness("omp"), "/nonexistent/omp-cli");
    EXPECT_EQ(none.state, HarnessStatus::State::NotFound);
    const HarnessStatus unknown = detectHarness(*findHarness("omp"), "/bin/true"); // found, no login probe
    EXPECT_EQ(unknown.state, HarnessStatus::State::Unknown);
    EXPECT_EQ(unknown.path, "/bin/true");
    const HarnessStatus yes = detectHarness(*findHarness("codex"), "/bin/true"); // `true login status` exits 0
    EXPECT_EQ(yes.state, HarnessStatus::State::LoggedIn);
    const HarnessStatus no = detectHarness(*findHarness("codex"), "/bin/false");
    EXPECT_EQ(no.state, HarnessStatus::State::NotLoggedIn);
}
