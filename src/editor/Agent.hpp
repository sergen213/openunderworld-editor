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
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "agent/Bridge.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/EditorTest.hpp"

namespace ou::editor {

struct EditorContext;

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
    void stop();                // the user's Stop: calls cancelled, the question closed, `onStop`
    void setPaused(bool p) { bridge.setPaused(p); }
    void setMode(agent::Mode m);
    std::function<void()> onStop; // the CLI runner ends its turn here
    // The History entry of the running Mutate / Destructive call made now (the tool reports it): idempotent.
    void settleHistory();
    uint64_t turnEntries() const { return turnEntries_; } // History entries made by agent turns (probe)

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

extern const char* const kStepVocabulary; // the header comment of EditorTest.hpp (generated at build time)

} // namespace ou::editor
