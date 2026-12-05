// The agent bridge core (docs/agent.md): tools registered by the editor, an MCP server (Mcp.hpp) that agent CLIs reach
// over the local socket, and the broker between them. Connection threads only queue calls; every tool runs on the
// editor's main thread between frames (pump(), once per drawn frame), one at a time, after the permission mode, the
// per-turn limits and a possible user question have let it through. No UI and no engine in here.
#pragma once

#include <any>
#include <chrono>
#include <deque>
#include <functional>
#include <future>
#include <map>
#include <optional>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/Permission.hpp"
#include "agent/Socket.hpp"

namespace ou::agent {

using Json = nlohmann::json;

struct Content {
    enum class Kind { Text, Image } kind = Kind::Text;
    std::string text;        // Text
    std::string data, mime;  // Image: base64 data, "image/png"
};

struct ToolResult {
    bool pending = false; // not finished: run is called again next frame with the same Call
    bool isError = false;
    std::vector<Content> content;
    std::string summary; // one line for the transcript
    static ToolResult ok(std::string text, std::string summary = "") {
        ToolResult r;
        r.summary = summary.empty() ? text.substr(0, text.find('\n')).substr(0, 160) : std::move(summary);
        r.content.push_back({Content::Kind::Text, std::move(text), {}, {}});
        return r;
    }
    static ToolResult error(std::string text) {
        ToolResult r = ok(std::move(text));
        r.isError = true;
        return r;
    }
    static ToolResult wait() {
        ToolResult r;
        r.pending = true;
        return r;
    }
};

// What a call is, decided from the tool and its arguments (before it runs).
struct Classified {
    Class cls = Class::Mutate;
    std::string grantKey;  // Destructive: "<tool>:<target>" (what "Allow for this chat" remembers)
    std::string describe;  // one line for the question and the transcript ("set-transform position [1,2,3]")
    std::string refuse;    // non-empty: bad arguments, refused before anything else
};

struct Call {
    uint64_t id = 0;
    uint64_t turn = 0;
    std::string tool;
    Json args;
    uint64_t frames = 0; // pumps this call has run in (0 on its first)
    std::any state;      // the tool's own state across frames
};

struct ToolDef {
    std::string name, title, description;
    Json inputSchema = {{"type", "object"}, {"properties", Json::object()}};
    bool readOnlyHint = false;    // MCP annotations
    bool destructiveHint = false;
    std::function<Classified(const Json& args)> classify; // null: Mutate
    std::function<ToolResult(Call&)> run;                  // main thread
};

struct CallRecord {
    enum class Status { Queued, Asking, Running, Ok, Error, Denied, Cancelled };
    uint64_t id = 0, turn = 0;
    std::string tool, describe, summary;
    Class cls = Class::Read;
    Status status = Status::Queued;
    double ms = 0;
};

struct AskRequest {
    uint64_t callId = 0;
    std::string tool, describe;
    Class cls = Class::Mutate;
    std::string turnLabel;
};
enum class Answer { AllowOnce, AllowChat, Deny };

struct Limits {
    int maxCallsPerTurn = 200, maxMutationsPerTurn = 100, maxCallsPerMinute = 240;
};

class Bridge {
public:
    struct Hooks { // all on the main thread
        // Asks the user; `answer` is called (later, once) with the choice. Called at most one at a time.
        std::function<void(const AskRequest&, std::function<void(Answer)> answer)> ask;
        std::function<void()> cancelAsk;                       // the question is moot (Stop, the session ended)
        std::function<void(const CallRecord&)> finished;       // a call ended (any status): the transcript and the log
        std::function<void(const Call&, Class cls)> beforeRun; // a Mutate / Destructive call is about to start (the editor's history grouping)
        std::function<void(const Call&, Class cls)> afterRun;  // ... and has ended
        std::function<void()> stopped;                         // cancel(): the user's Stop (the CLI turn should end)
    };

    Bridge();
    ~Bridge();
    Bridge(const Bridge&) = delete;
    Bridge& operator=(const Bridge&) = delete;

    void addTool(ToolDef t);
    const std::vector<ToolDef>& tools() const { return tools_; }
    Hooks hooks;
    std::string instructions; // told to the agent in the MCP handshake
    // Read-only documents offered as MCP resources (resources/list, resources/read). `read` runs on a connection thread: static text only.
    struct Resource {
        std::string uri, name, description, mime = "text/markdown";
        std::function<std::string()> read;
    };
    std::vector<Resource> resources;

    // ---- the session (the bridge is off until started) ----
    struct Session {
        std::string socketPath, token;
    };
    std::string start(Session& out, const std::string& runtimeDir = ""); // "" = listening
    void stop();                                                         // ends the session: connections closed, calls cancelled
    bool running() const { return listener_.running(); }
    const Listener& listener() const { return listener_; }
    std::string version = "0";

    // ---- called by the main thread ----
    void pump();
    // A user message starts a turn: counters reset, a stopped turn may continue; `label` names the one History entry.
    void beginTurn(const std::string& userMessage);
    void endTurn();
    bool inTurn() const { return turn_ != 0; }
    uint64_t turn() const { return turn_; }
    const std::string& turnLabel() const { return turnLabel_; } // "Agent: <first words>"
    static std::string labelOf(const std::string& userMessage);
    // The user's Stop: queued and running calls end with an error, the open question is closed, further calls of this turn
    // are refused; hooks.stopped fires.
    void cancel(const std::string& why = "stopped by the user");
    bool cancelled() const { return cancelled_; }
    void setPaused(bool p) { paused_ = p; }
    bool paused() const { return paused_; }
    Mode mode() const { return mode_; }
    void setMode(Mode m) { mode_ = m; }
    Grants& grants() { return grants_; }
    Limits limits;
    // Counted this turn.
    int turnCalls() const { return turnCalls_; }
    int turnMutations() const { return turnMutations_; }
    const std::deque<CallRecord>& transcript() const { return transcript_; }
    size_t pendingCalls() const; // queued + the running one (main thread)
    uint64_t calls() const { return totalCalls_; }

    // ---- called by connection threads (and tests) ----
    struct Request {
        uint64_t id = 0;
        std::string tool;
        Json args;
        std::promise<ToolResult> done;
        std::atomic<bool> abandoned{false};
    };
    std::shared_ptr<Request> submit(std::string tool, Json args, std::future<ToolResult>& result);
    void abandon(uint64_t requestId); // the client cancelled / left: queued, it is dropped
    Json listTools() const;           // MCP tools/list

private:
    struct Running {
        std::shared_ptr<Request> req;
        Call call;
        Classified how;
        Class cls = Class::Read;
        const ToolDef* def = nullptr;
        std::chrono::steady_clock::time_point started;
        enum class Phase { Asking, Running } phase = Phase::Running;
        std::optional<Answer> answer;
    };
    void finish(std::shared_ptr<Request>& req, ToolResult r, CallRecord::Status st, const Classified* how, Class cls, const std::string& tool, double ms);
    void record(uint64_t id, CallRecord rec);
    void admit(std::shared_ptr<Request> req);
    void step(Running& r);
    const ToolDef* find(const std::string& name) const;

    std::vector<ToolDef> tools_;
    Listener listener_;
    Mode mode_ = Mode::Ask;
    Grants grants_;
    bool paused_ = false, cancelled_ = false;
    uint64_t turn_ = 0, turnCounter_ = 0, totalCalls_ = 0;
    std::string turnLabel_;
    int turnCalls_ = 0, turnMutations_ = 0;
    std::deque<std::chrono::steady_clock::time_point> recent_;
    std::deque<CallRecord> transcript_;
    std::optional<Running> running_;

    mutable std::mutex mutex_; // inbox_, nextId_
    std::deque<std::shared_ptr<Request>> inbox_;
    uint64_t nextId_ = 1;
    std::map<uint64_t, std::weak_ptr<Request>> live_; // submitted, not finished: abandon()'s lookup
    std::atomic<bool> closed_{false};
};

} // namespace ou::agent
