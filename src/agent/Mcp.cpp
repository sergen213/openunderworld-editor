#include "agent/Mcp.hpp"

#include <algorithm>
#include <chrono>
#include <future>

#include "agent/Socket.hpp"

namespace ou::agent {

const char* const McpConnection::kVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05", nullptr};

namespace {
constexpr size_t kMaxLine = 16u << 20;
constexpr size_t kMaxText = 120 * 1024; // a tool's text answer is cut here
} // namespace

McpConnection::McpConnection(Bridge& bridge, int fd, std::function<bool(const std::string&)> send) : bridge_(bridge), fd_(fd), send_(std::move(send)) {
    if (!send_) send_ = [this](const std::string& s) { return writeAll(fd_, s); };
}

McpConnection::~McpConnection() { join(); }

void McpConnection::join() {
    std::vector<std::unique_ptr<Work>> work;
    {
        std::lock_guard lock(workMutex_);
        work.swap(work_);
    }
    for (auto& w : work)
        if (w->thread.joinable()) w->thread.join();
}

void McpConnection::emit(const Json& message) {
    const std::string line = message.dump(-1, ' ', false, Json::error_handler_t::replace) + "\n";
    std::lock_guard lock(writeMutex_);
    if (!send_(line)) peerGone_ = true;
}

void McpConnection::reply(const Json& id, Json result) { emit({{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}}); }

void McpConnection::replyError(const Json& id, int code, const std::string& message) {
    emit({{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}});
}

void McpConnection::serve() {
    LineReader in(fd_);
    std::string line;
    while (in.readLine(line, kMaxLine)) handle(line);
    peerGone_ = true;
    {
        // The client left: whatever of its calls is still waiting is dropped.
        std::lock_guard lock(workMutex_);
        for (auto& [k, id] : byRpcId_) bridge_.abandon(id);
    }
    join();
}

void McpConnection::handle(const std::string& line) {
    const Json msg = Json::parse(line, nullptr, false);
    if (msg.is_discarded() || !msg.is_object()) return replyError(nullptr, -32700, "parse error");
    const Json id = msg.contains("id") ? msg["id"] : Json();
    const bool isRequest = msg.contains("id") && msg.contains("method");
    const std::string method = msg.value("method", "");
    const Json params = msg.contains("params") ? msg["params"] : Json::object();
    if (!msg.contains("method")) return; // a response to something we never asked
    if (method == "initialize") {
        std::string asked = params.is_object() ? params.value("protocolVersion", "") : "";
        std::string use = kVersions[1];
        for (const char* const* v = kVersions; *v; ++v)
            if (asked == *v) use = asked;
        Json result = {{"protocolVersion", use},
                       {"capabilities", {{"tools", {{"listChanged", false}}}, {"resources", {{"listChanged", false}, {"subscribe", false}}}}},
                       {"serverInfo", {{"name", "ou-editor"}, {"title", "OpenUnderworld Editor"}, {"version", bridge_.version}}}};
        if (!bridge_.instructions.empty()) result["instructions"] = bridge_.instructions;
        return reply(id, std::move(result));
    }
    if (method == "notifications/initialized" || method == "initialized") return;
    if (method == "notifications/cancelled") {
        const std::string key = params.contains("requestId") ? params["requestId"].dump() : "";
        std::lock_guard lock(workMutex_);
        if (const auto it = byRpcId_.find(key); it != byRpcId_.end()) bridge_.abandon(it->second);
        return;
    }
    if (!isRequest) return; // other notifications
    if (method == "ping") return reply(id, Json::object());
    if (method == "tools/list") return reply(id, {{"tools", bridge_.listTools()}});
    if (method == "resources/list") {
        Json list = Json::array();
        for (const auto& r : bridge_.resources) list.push_back({{"uri", r.uri}, {"name", r.name}, {"description", r.description}, {"mimeType", r.mime}});
        return reply(id, {{"resources", list}});
    }
    if (method == "resources/read") {
        const std::string uri = params.value("uri", "");
        for (const auto& r : bridge_.resources)
            if (r.uri == uri) return reply(id, {{"contents", Json::array({{{"uri", r.uri}, {"mimeType", r.mime}, {"text", r.read()}}})}});
        return replyError(id, -32002, "no resource " + uri);
    }
    if (method == "resources/templates/list") return reply(id, {{"resourceTemplates", Json::array()}});
    if (method == "prompts/list") return reply(id, {{"prompts", Json::array()}});
    if (method == "tools/call") return callTool(id, params);
    replyError(id, -32601, "method not found: " + method);
}

void McpConnection::callTool(const Json& id, const Json& params) {
    if (!params.is_object() || !params.contains("name") || !params["name"].is_string()) return replyError(id, -32602, "tools/call needs a tool name");
    {   // finished workers are reaped
        std::lock_guard lock(workMutex_);
        std::erase_if(work_, [](std::unique_ptr<Work>& w) {
            if (!w->done) return false;
            if (w->thread.joinable()) w->thread.join();
            return true;
        });
    }
    std::future<ToolResult> fut;
    auto req = bridge_.submit(params["name"], params.contains("arguments") ? params["arguments"] : Json::object(), fut);
    const Json token = params.contains("_meta") && params["_meta"].is_object() && params["_meta"].contains("progressToken") ? params["_meta"]["progressToken"] : Json();
    auto w = std::make_unique<Work>();
    w->key = id.dump(), w->requestId = req->id;
    Work* raw = w.get();
    {
        std::lock_guard lock(workMutex_);
        byRpcId_[w->key] = req->id;
        work_.push_back(std::move(w));
    }
    // A thread per call: the reader keeps reading (cancel notifications, pings) while the main thread works.
    raw->thread = std::thread([this, id, token, raw, f = std::move(fut), reqId = req->id]() mutable {
        int tick = 0;
        while (f.wait_for(std::chrono::seconds(3)) != std::future_status::ready) {
            if (peerGone_) {
                bridge_.abandon(reqId);
                break;
            }
            if (!token.is_null()) // keeps the client's request timeout from firing while the call waits (paused, a question)
                emit({{"jsonrpc", "2.0"}, {"method", "notifications/progress"}, {"params", {{"progressToken", token}, {"progress", ++tick}, {"message", "waiting for the editor"}}}});
        }
        if (f.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            ToolResult r = f.get();
            Json content = Json::array();
            for (const auto& c : r.content) {
                if (c.kind == Content::Kind::Image) {
                    content.push_back({{"type", "image"}, {"data", c.data}, {"mimeType", c.mime}});
                } else {
                    std::string t = c.text;
                    if (t.size() > kMaxText) t.resize(kMaxText), t += "\n[... cut: the answer was longer than " + std::to_string(kMaxText) + " bytes]";
                    content.push_back({{"type", "text"}, {"text", t}});
                }
            }
            if (content.empty()) content.push_back({{"type", "text"}, {"text", "ok"}});
            reply(id, {{"content", content}, {"isError", r.isError}});
        }
        {
            std::lock_guard lock(workMutex_);
            byRpcId_.erase(raw->key);
        }
        raw->done = true;
    });
}

} // namespace ou::agent
