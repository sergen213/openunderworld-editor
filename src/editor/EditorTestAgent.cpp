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
//   agent.cancelled, agent.grants, agent.transcript.count, agent.transcript.<i>.tool|status|class|describe|summary, agent.result.<name>.done|error|text|images|summary|json:<pointer>,
//   agent.asking (the question's title, null none), agent.socket.exists|mode|dirMode, agent.refused (connections turned away),
//   agent.history.undo (the label of the next undo), agent.config.mode (the MCP config file's mode), agent.tools (count).
// The chat (AgentChat.hpp; the Agent panel's logic):
//   {"do": "chat-settings", "backend": "claude|omp|pi|codex|generic|mock", "command": "env:OU_AGENT_MOCK" (env:NAME = that variable's value; env:NAME/rest appends /rest), "args": "...",
//    "passEnv": "A B", "fullAccess": false, "model": "", "autoAttach": true, "consent": true, "maxSteps": 200} (each optional) |
//   {"do": "chat-send", "text": "...", "attach": true} | {"do": "chat-detect"} | {"do": "chat-stop"} | {"do": "chat-new"} | {"do": "chat-clear"} |
//   {"do": "chat-feedback", "kind": "right|undo|again"} | {"do": "chat-answer", "button": "Allow once|Allow changes for the chat|Deny"} (the inline question),
//   probes: chat.status (idle|thinking|running tool|waiting for you), chat.busy, chat.detecting, chat.harness.<id>.state|path|detail (notfound|loggedin|notloggedin|unknown; step chat-detect), chat.count, chat.<i>.kind|text|has:<substring>|tool|state|args|attachment|images|imageBytes (i < 0 from the end),
//   chat.sessionId, chat.consent, chat.file.exists, chat.file.items, chat.stderr, chat.briefing (text), chat.resources (count of MCP resources).
#include <sys/stat.h>
#include <unistd.h>

#include <chrono>
#include <thread>

#include "agent/Mcp.hpp"
#include "agent/Socket.hpp"
#include "editor/Agent.hpp"
#include "editor/AgentChat.hpp"
#include <fstream>
#include "editor/EditorContext.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

using agent::Json;

std::string resolveEnv(const std::string& v) {
    if (v.rfind("env:", 0) != 0) return v;
    const std::string name = v.substr(4, v.find('/') == std::string::npos ? std::string::npos : v.find('/') - 4); // env:NAME or env:NAME/rest
    const char* e = std::getenv(name.c_str());
    return std::string(e ? e : "") + (v.find('/') == std::string::npos ? "" : v.substr(v.find('/')));
}

std::optional<std::string> chatStep(EditorContext& c, const std::string& d, const Json& s) {
    AgentChat& chat = *c.agent->chat;
    if (d == "chat-settings") {
        agent::Settings st = s.contains("backend") ? chat.settingsFor(s["backend"].get<std::string>()) : chat.settings(); // a harness' own command / model
        if (s.contains("command")) st.command = resolveEnv(s["command"].get<std::string>());
        if (s.contains("args")) st.args = agent::splitArgs(resolveEnv(s["args"].get<std::string>()));
        if (s.contains("passEnv")) st.passEnv = agent::splitArgs(s["passEnv"].get<std::string>());
        st.fullAccess = s.value("fullAccess", st.fullAccess), st.model = s.value("model", st.model);
        chat.setSettings(st);
        if (s.contains("autoAttach")) chat.setAutoAttach(s["autoAttach"].get<bool>());
        if (s.contains("consent")) c.prefs.set("/agent/consent", s["consent"].get<bool>());
        if (s.contains("maxSteps")) c.prefs.set("/agent/maxCallsPerTurn", s["maxSteps"]), c.agent->bridge.limits.maxCallsPerTurn = s["maxSteps"].get<int>();
        return std::string();
    }
    if (d == "chat-send") return chat.send(s.value("text", ""), s.value("attach", chat.autoAttach()));
    if (d == "chat-detect") return chat.detect(), std::string(); // then wait-until chat.detecting eq false
    if (d == "chat-stop") return chat.stop(), std::string();
    if (d == "chat-new") return chat.newChat(), std::string();
    if (d == "chat-clear") return chat.clearView(), std::string();
    if (d == "chat-feedback") return chat.feedback(s.value("kind", ""));
    if (d == "chat-answer") {
        if (!c.agent->asking()) return std::string("no question is open in the chat");
        const std::string b = s.value("button", "");
        c.agent->answerAsk(b == "Allow once" ? agent::Answer::AllowOnce : b == "Deny" ? agent::Answer::Deny : agent::Answer::AllowChat);
        return std::string();
    }
    return "unknown chat step " + d;
}

std::optional<std::string> agentStep(EditorContext& c, const std::string& d, const Json& s) {
    if (d.rfind("chat-", 0) == 0 && c.agent) return chatStep(c, d, s);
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

std::optional<Json> chatProbe(EditorContext& c, const std::string& n) {
    AgentChat& chat = *c.agent->chat;
    const auto& items = chat.transcript.items;
    if (n == "chat.status") return AgentChat::statusName(chat.status());
    if (n == "chat.busy") return chat.busy();
    if (n == "chat.detecting") return chat.detecting();
    if (n.rfind("chat.harness.", 0) == 0) { // chat.harness.<id>.state|path|detail (what the panel shows after "Check again")
        const size_t dot = n.rfind('.');
        const auto all = chat.statuses();
        const auto it = all.find(n.substr(13, dot - 13));
        if (it == all.end()) return std::string("unprobed");
        const std::string f = n.substr(dot + 1);
        using St = agent::HarnessStatus::State;
        if (f == "path") return it->second.path;
        if (f == "detail") return it->second.detail;
        return std::string(it->second.state == St::NotFound ? "notfound" : it->second.state == St::LoggedIn ? "loggedin" : it->second.state == St::NotLoggedIn ? "notloggedin" : "unknown");
    }
    if (n == "chat.count") return items.size();
    if (n == "chat.sessionId") return chat.transcript.sessionId;
    if (n == "chat.consent") return chat.consented();
    if (n == "chat.stderr") return chat.stderrTail().empty() ? std::string() : chat.stderrTail().back();
    if (n == "chat.briefing") return c.agent->briefing();
    if (n == "chat.resources") return c.agent->bridge.resources.size();
    if (n == "chat.file.exists") return !chat.chatFile().empty() && std::filesystem::exists(chat.chatFile());
    if (n == "chat.file.items") {
        std::ifstream in(chat.chatFile());
        const Json j = Json::parse(in, nullptr, false);
        return j.is_object() && j.contains("items") ? Json(j["items"].size()) : Json();
    }
    const std::string rest = n.substr(5);
    const size_t dot = rest.find('.');
    if (dot == std::string::npos) return Json();
    int i = std::atoi(rest.substr(0, dot).c_str());
    if (i < 0) i += int(items.size());
    if (i < 0 || size_t(i) >= items.size()) return Json();
    const auto& it = items[size_t(i)];
    const std::string f = rest.substr(dot + 1);
    static const char* const kinds[] = {"user", "agent", "tool", "note", "error"};
    static const char* const states[] = {"running", "ok", "error", "denied"};
    if (f == "kind") return kinds[int(it.kind)];
    if (f == "text") return it.text;
    if (f.rfind("has:", 0) == 0) return it.text.find(f.substr(4)) != std::string::npos || it.args.find(f.substr(4)) != std::string::npos;
    if (f == "tool") return it.tool;
    if (f == "args") return it.args;
    if (f == "state") return states[int(it.state)];
    if (f == "attachment") return it.attachment;
    if (f == "images") return it.images.size();
    if (f == "imageBytes") return it.images.empty() ? 0 : it.images[0].base64.size();
    return Json();
}

std::optional<Json> agentProbe(EditorContext& c, const std::string& n) {
    if (n.rfind("chat.", 0) == 0 && c.agent) return chatProbe(c, n);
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
    if (n == "agent.asking") return c.prompt && c.prompt->title.rfind("Agent:", 0) == 0 ? Json(c.prompt->title) : a->asking() ? Json("Agent: " + a->asking()->tool) : Json();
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
        if (f.rfind("json:", 0) == 0) { // a value of the result's JSON text by JSON pointer, e.g. agent.result.x.json:/items/0/key (null when absent)
            std::string text;
            for (const auto& x : tc.result->content)
                if (x.kind == agent::Content::Kind::Text) text += x.text;
            Json parsed = Json::parse(text, nullptr, false);
            try {
                return parsed.is_discarded() ? Json() : parsed.at(Json::json_pointer(f.substr(5)));
            } catch (const Json::exception&) {
                return Json();
            }
        }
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
                                                    "agent-limits", "agent-connect", "chat-settings", "chat-detect", "chat-send", "chat-stop", "chat-new", "chat-clear", "chat-feedback", "chat-answer"},
                                          .step = agentStep,
                                          .probe = agentProbe,
                                          .check = agentCheck}};

} // namespace
} // namespace ou::editor
