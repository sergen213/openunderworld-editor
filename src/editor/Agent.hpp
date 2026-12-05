// The agent bridge inside the editor (docs/agent.md): the ImGui-free core is src/agent (MCP over a local socket, the
// broker, permissions); this is its binding to the editor. AgentServices registers the tools (AgentTools.cpp) that run
// the editor's own commands, test steps and probes on the main thread between frames, answers the permission questions
// through the editor's modal prompt, and folds every change of one agent turn into ONE History entry.
//
// The bridge is off until a session is started (command agent.session-start, or an agent panel). A session is one socket
// and one token; `mcpConfig()` is what an agent CLI needs to reach it.
#pragma once

#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "agent/Bridge.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/EditorTest.hpp"

namespace ou::editor {

struct EditorContext;
class AgentChat;

class AgentServices {
public:
    AgentServices(EditorContext& ctx, EditorTest::Host& host);
    ~AgentServices();
    AgentServices(const AgentServices&) = delete;
    AgentServices& operator=(const AgentServices&) = delete;

    EditorContext& ctx;
    EditorTest::Host& host;
    agent::Bridge bridge;

    // ---- session ----
    // Starts the bridge (limits and mode read from the preferences /agent/*): "" = listening, else why not. Writes the MCP
    // config file (0600) next to the socket.
    std::string startSession();
    void stopSession();
    bool active() const { return bridge.running(); }
    const agent::Bridge::Session& session() const { return session_; }
    // The MCP server entry an agent CLI is started with: {"mcpServers": {"ou-editor": {command, args, env}}} (Claude Code's
    // --mcp-config format; omp / codex take the same command, args and env).
    nlohmann::json mcpConfig() const;
    const std::filesystem::path& mcpConfigFile() const { return configFile_; }
    // The editor binary an agent CLI launches as the stdio proxy (this process's own executable).
    static std::string selfExecutable();

    // ---- one user message = one turn ----
    void beginTurn(const std::string& userMessage);
    void endTurn();
    void userStop();            // Stop button / Shift+Esc: the chat's turn when it has one, else the bridge's
    void stop();                // the user's Stop: calls cancelled, the question closed, `onStop`
    void setPaused(bool p) { bridge.setPaused(p); }
    void setMode(agent::Mode m);
    std::function<void()> onStop; // the CLI runner ends its turn here
    // The History entry of the running Mutate / Destructive call made now (the tool reports it): idempotent.
    void settleHistory();
    uint64_t turnEntries() const { return turnEntries_; } // History entries made by agent turns (probe)

    // ---- the chat with an agent CLI (AgentChat.hpp): the Agent panel and its commands drive it ----
    std::unique_ptr<AgentChat> chat;
    // The permission question inline in the Agent panel while `inlineAsks` says it is on screen (else the modal prompt).
    std::function<bool()> inlineAsks;
    const agent::AskRequest* asking() const { return pendingAsk_ ? &pendingAsk_->request : nullptr; }
    void answerAsk(agent::Answer a);
    std::function<void(const agent::CallRecord&)> onCallFinished; // every finished call (after the Log line)
    // The briefing the agent CLI is started with: what the editor is, its tools (live), the rules.
    std::string briefing() const;

    // ---- screenshots (the viewport_screenshot tool and the chat's "Attach viewport"): asked now, ready a few frames later ----
    struct Shot {
        std::string panel = "Viewport";
        int maxWidth = 1024;
        std::filesystem::path file;
        int frames = 0;
    };
    struct ShotResult {
        std::string error, png, label; // png: PNG bytes
        int w = 0, h = 0;
        bool flat = false; // nothing drawn there
    };
    std::string startShot(Shot& s, const std::string& panel, int maxWidth); // "" = asked
    bool pollShot(Shot& s, ShotResult& out);                                 // true: `out` is the result (or the error)

    // ---- the editor's frame ----
    void pump(); // once per drawn (not loading) frame: the question, the tool in flight

    // ---- editor tests: tool calls through the bridge's own queue, results kept by name ----
    struct TestCall {
        std::future<agent::ToolResult> future;
        std::optional<agent::ToolResult> result;
    };
    std::map<std::string, TestCall> testCalls;

private:
    void ask(const agent::AskRequest& r, std::function<void(agent::Answer)> answer);
    void cancelAsk();
    void showAsk();
    void beforeMutation();
    void afterMutation();
    agent::Bridge::Session session_;
    std::filesystem::path configFile_;
    struct PendingAsk {
        agent::AskRequest request;
        std::function<void(agent::Answer)> answer;
        bool shown = false;
    };
    std::optional<PendingAsk> pendingAsk_;
    // History grouping: the entry index the turn's first change made, the position after the last agent call, and the
    // position when the running call began.
    std::optional<size_t> turnStart_;
    size_t groupEnd_ = 0, callStart_ = 0;
    uint64_t turnEntries_ = 0;
    bool mutating_ = false; // a Mutate / Destructive call is between beforeMutation and afterMutation
};

// Registered in EditorApp's constructor: the tools (AgentTools.cpp) and the commands (Agent.cpp).
void registerAgentTools(AgentServices& a);
void registerAgentCommands(CommandRegistry& r);

// Which agent permission class an editor command / test step / probe belongs to (AgentTools.cpp; unit-tested).
agent::Class commandClass(const std::string& id);
agent::Class stepClass(const nlohmann::json& step);
// "" = the probe may be read by the agent, else why not (probes that read files, preferences of the agent itself).
std::string probeProblem(const std::string& name);

// docs/agent-reference.md: the briefing's rules, the permission classes and the step / probe vocabulary (`ou-editor --agent-reference`; also the MCP resource ou-editor://reference).
std::string agentReference();

extern const char* const kStepVocabulary; // the header comment of EditorTest.hpp (generated at build time)

} // namespace ou::editor
