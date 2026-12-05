// Editor-test module "agent" (TestModule.hpp): drives the agent bridge from a scenario. Tool calls go through the
// bridge's own queue (the path a connected agent's calls take), not around it.
//
//   {"do": "agent-start", "mode": "read-only|ask|auto"?}  | {"do": "agent-stop"} | {"do": "agent-mode", "mode": "ask"} |
//   {"do": "agent-turn", "message": "make the room red"} (a user message: counters reset, one History entry) | {"do": "agent-end-turn"} |
//   {"do": "agent-call", "tool": "editor_step", "args": {...}, "as": "c1"} (queued; the result is read with the probes) |
//   {"do": "agent-cancel"} (the user's Stop) | {"do": "agent-pause", "on": true} |
//   {"do": "agent-limits", "maxCallsPerTurn": 3, "maxMutationsPerTurn": 2, "maxCallsPerMinute": 100} |
//   {"do": "agent-connect", "as": "bridge"} (a real client of the socket: connects with the token, speaks MCP; "token": "wrong" is refused),
//   probes: agent.active, agent.mode, agent.turn, agent.turnLabel, agent.turnEntries, agent.calls, agent.turnCalls, agent.pending, agent.paused,
//   agent.cancelled, agent.grants, agent.transcript.count, agent.transcript.<i>.tool|status|class|describe|summary, agent.result.<name>.done|error|text|images|summary,
//   agent.asking (the question's title, null none), agent.socket.exists|mode|dirMode, agent.refused (connections turned away),
//   agent.history.undo (the label of the next undo), agent.config.mode (the MCP config file's mode), agent.tools (count).
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <thread>

#include "agent/Mcp.hpp"
#include "agent/Socket.hpp"
#include "editor/Agent.hpp"
#include "editor/EditorContext.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

using agent::Json;

std::optional<std::string> agentStep(EditorContext& c, const std::string& d, const Json& s) {
    if (d.rfind("agent-", 0) != 0) return std::nullopt;
    AgentServices* a = c.agent;
    if (!a) return std::string("no agent services");
    if (d == "agent-start") {
        if (s.contains("mode")) {
            agent::Mode m;
            if (!agent::parseMode(s["mode"], m)) return std::string("mode is read-only | ask | auto");
            c.prefs.set("/agent/mode", s["mode"]);
        }
        return a->startSession();
    }
    if (d == "agent-stop") return a->stopSession(), std::string();
    if (d == "agent-mode") {
        agent::Mode m;
        if (!agent::parseMode(s["mode"], m)) return std::string("mode is read-only | ask | auto");
        return a->setMode(m), std::string();
    }
    if (d == "agent-turn") return a->beginTurn(s.value("message", "")), std::string();
    if (d == "agent-end-turn") return a->endTurn(), std::string();
    if (d == "agent-cancel") return a->stop(), std::string();
    if (d == "agent-pause") return a->setPaused(s.value("on", true)), std::string();
    if (d == "agent-limits") {
        a->bridge.limits.maxCallsPerTurn = s.value("maxCallsPerTurn", a->bridge.limits.maxCallsPerTurn);
        a->bridge.limits.maxMutationsPerTurn = s.value("maxMutationsPerTurn", a->bridge.limits.maxMutationsPerTurn);
        a->bridge.limits.maxCallsPerMinute = s.value("maxCallsPerMinute", a->bridge.limits.maxCallsPerMinute);
        return std::string();
    }
    if (d == "agent-call") {
        AgentServices::TestCall tc;
        a->bridge.submit(s["tool"], s.value("args", Json::object()), tc.future);
        a->testCalls[s.value("as", s["tool"].get<std::string>())] = std::move(tc);
        return std::string();
    }
    if (d == "agent-connect") { // the transport, as a client sees it: the hello, then MCP over the socket (the answer is read at once)
        if (!a->active()) return std::string("no session");
        std::string error;
        const int fd = agent::connectAndAuth(a->session().socketPath, s.value("token", a->session().token), error);
        if (fd < 0) return error;
        agent::LineReader in(fd);
        std::string line;
        const bool wrote = agent::writeAll(fd, R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})" "\n");
        const bool got = wrote && in.readLine(line, 1 << 20, 3000);
        ::close(fd);
        if (!got) return std::string("no answer");
        const Json j = Json::parse(line, nullptr, false);
        if (!j.is_object() || !j.contains("result")) return "bad answer " + line.substr(0, 200);
        a->testCalls[s.value("as", "connect")].result = agent::ToolResult::ok(std::to_string(j["result"]["tools"].size()) + " tools");
        return std::string();
    }
    return "unknown agent step " + d;
}

std::optional<Json> agentProbe(EditorContext& c, const std::string& n) {
    if (n.rfind("agent.", 0) != 0) return std::nullopt;
    AgentServices* a = c.agent;
    if (!a) return Json();
    auto& b = a->bridge;
    if (n == "agent.active") return a->active();
    if (n == "agent.mode") return agent::modeName(b.mode());
    if (n == "agent.turn") return b.turn();
    if (n == "agent.turnLabel") return b.turnLabel();
    if (n == "agent.turnEntries") return a->turnEntries();
    if (n == "agent.calls") return b.calls();
    if (n == "agent.turnCalls") return b.turnCalls();
    if (n == "agent.pending") return b.pendingCalls();
    if (n == "agent.paused") return b.paused();
    if (n == "agent.cancelled") return b.cancelled();
    if (n == "agent.grants") return b.grants().keys.size();
    if (n == "agent.tools") return b.tools().size();
    if (n == "agent.refused") return b.listener().refused();
    if (n == "agent.asking") return c.prompt && c.prompt->title.rfind("Agent:", 0) == 0 ? Json(c.prompt->title) : Json();
    if (n == "agent.history.undo") return c.history.canUndo() ? Json(c.history.undoLabel()) : Json();
    if (n == "agent.transcript.count") return b.transcript().size();
    if (n.rfind("agent.transcript.", 0) == 0) { // agent.transcript.<i>.<field>; a negative index counts from the end
        const std::string rest = n.substr(17);
        const size_t dot = rest.find('.');
        if (dot == std::string::npos) return Json();
        int i = std::atoi(rest.substr(0, dot).c_str());
        const auto& t = b.transcript();
        if (i < 0) i += int(t.size());
        if (i < 0 || size_t(i) >= t.size()) return Json();
        const auto& r = t[size_t(i)];
        const std::string f = rest.substr(dot + 1);
        static const char* const names[] = {"queued", "asking", "running", "ok", "error", "denied", "cancelled"};
        if (f == "tool") return r.tool;
        if (f == "status") return names[int(r.status)];
        if (f == "class") return agent::className(r.cls);
        if (f == "describe") return r.describe;
        if (f == "summary") return r.summary;
        return Json();
    }
    if (n.rfind("agent.socket.", 0) == 0 || n == "agent.config.mode") {
        struct stat st{};
        const std::string path = n == "agent.config.mode" ? a->mcpConfigFile().string() : n == "agent.socket.dirMode" ? std::filesystem::path(a->session().socketPath).parent_path().string() : a->session().socketPath;
        if (!a->active() || ::stat(path.c_str(), &st) != 0) return n == "agent.socket.exists" ? Json(false) : Json();
        if (n == "agent.socket.exists") return S_ISSOCK(st.st_mode);
        return int(st.st_mode & 0777); // decimal: 384 = 0600, 448 = 0700
    }
    if (n.rfind("agent.result.", 0) == 0) { // agent.result.<name>.<field>
        const std::string rest = n.substr(13);
        const size_t dot = rest.rfind('.');
        if (dot == std::string::npos) return Json();
        auto it = a->testCalls.find(rest.substr(0, dot));
        if (it == a->testCalls.end()) return Json();
        auto& tc = it->second;
        if (!tc.result && tc.future.valid() && tc.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) tc.result = tc.future.get();
        const std::string f = rest.substr(dot + 1);
        if (f == "done") return tc.result.has_value();
        if (!tc.result) return Json();
        if (f == "error") return tc.result->isError;
        if (f == "summary") return tc.result->summary;
        if (f == "images") return std::count_if(tc.result->content.begin(), tc.result->content.end(), [](const auto& x) { return x.kind == agent::Content::Kind::Image; });
        if (f == "imageBytes") {
            for (const auto& x : tc.result->content)
                if (x.kind == agent::Content::Kind::Image) return x.data.size();
            return 0;
        }
        if (f == "text") {
            for (const auto& x : tc.result->content)
                if (x.kind == agent::Content::Kind::Text) return x.text;
            return "";
        }
    }
    return std::nullopt;
}

std::string agentCheck(const std::string& d, const Json& s) {
    if ((d == "agent-mode") && !s.contains("mode")) return d + " needs \"mode\"";
    if (d == "agent-call" && !(s.contains("tool") && s["tool"].is_string())) return "agent-call needs \"tool\"";
    return "";
}

const TestModuleRegistration kAgentTests{{.name = "agent",
                                          .order = 1900,
                                          .steps = {"agent-start", "agent-stop", "agent-mode", "agent-turn", "agent-end-turn", "agent-call", "agent-cancel", "agent-pause",
                                                    "agent-limits", "agent-connect"},
                                          .step = agentStep,
                                          .probe = agentProbe,
                                          .check = agentCheck}};

} // namespace
} // namespace ou::editor
