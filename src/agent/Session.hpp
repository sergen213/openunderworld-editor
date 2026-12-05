// The agent CLI as a child process (docs/agent.md "Backends"): one process per user message, in its own process group,
// killed with the editor; its stdout / stderr are read on a worker thread and handed to the editor's frame as Events.
// Adapters turn a CLI's output into Events: "claude" (Claude Code's headless stream-json, which the test mock speaks
// too), "generic" (any CLI: the message on stdin or in {prompt}, stdout lines are the answer).
#pragma once

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "agent/Chat.hpp"

namespace ou::agent {

struct Settings {
    std::string backend = "claude"; // claude | generic | mock (the claude protocol, for tests)
    std::string command = "claude";
    std::vector<std::string> args;    // appended (claude) / the whole argument list with {placeholders} (generic)
    std::vector<std::string> passEnv; // environment variable NAMES handed on to the CLI (never values stored)
    bool fullAccess = false;          // claude: its own file / shell tools too (else only the editor's tools)
    std::string model;                // claude: --model
};

// What one user message needs to start the CLI.
struct Turn {
    std::string text;
    std::vector<ChatImage> images;    // attached to the message (claude: image blocks)
    std::string resumeId;             // the CLI's conversation to continue, "" a new one
    std::filesystem::path mcpConfig;  // the bridge's MCP config file
    std::filesystem::path briefing;   // the generated briefing (system prompt addition)
    std::string briefingText;         // generic: prepended to the first message
    std::string socket, token, proxy; // the bridge's, for {placeholders} and the child's environment
    std::filesystem::path cwd;        // the project folder
};

struct Spawn {
    std::vector<std::string> argv;
    std::map<std::string, std::string> env; // the whole child environment
    std::filesystem::path cwd;
    std::string stdinData;
};

struct Event {
    enum class Kind : uint8_t { SessionId, TextDelta, Text, ToolUse, ToolResult, TurnDone, Error, Stderr, Exited };
    Kind kind = Kind::Text;
    std::string text;   // delta / text / result text / error / stderr line / session id
    std::string id;     // tool call id
    std::string name;   // tool name (without the "mcp__ou-editor__" prefix)
    nlohmann::json input;
    bool isError = false;
    std::vector<ChatImage> images;
    int code = 0;       // Exited: the exit status (128 + signal)
    bool stopped = false; // Exited: the user's Stop ended it
};

// ---- pure parts (unit-tested) ----
// "" = ok, else why the CLI cannot be started.
std::string buildSpawn(const Settings& s, const Turn& t, Spawn& out);
// One output line of the CLI -> events (claude: stream-json; generic: the line is a text delta).
void parseLine(const std::string& backend, const std::string& line, std::vector<Event>& out);
// Shell-like words: whitespace separated, 'single' and "double" quotes, backslash escapes inside double quotes.
std::vector<std::string> splitArgs(const std::string& line);
std::string joinArgs(const std::vector<std::string>& args);

class SessionManager {
public:
    SessionManager() = default;
    ~SessionManager(); // kills the process group
    SessionManager(const SessionManager&) = delete;
    SessionManager& operator=(const SessionManager&) = delete;

    // "" = started. One process at a time.
    std::string start(const Settings& s, const Turn& t);
    bool busy() const; // a process is running or its events are not all taken
    void stop();       // SIGTERM to the group, SIGKILL after 1.5 s; the Exited event says `stopped`
    // Takes the events since the last call (never blocks).
    void poll(std::vector<Event>& out);
    long pid() const { return pid_; }

private:
    void run(std::string backend);
    void join();
    mutable std::mutex m_;
    std::vector<Event> queue_;
    std::thread reader_, writer_;
    std::atomic<bool> running_{false}, stopRequested_{false};
    long pid_ = 0;
    int out_ = -1, err_ = -1;
};

} // namespace ou::agent
