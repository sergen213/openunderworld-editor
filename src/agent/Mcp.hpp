// MCP (Model Context Protocol, JSON-RPC 2.0, one message per line) for one connection of the agent bridge: the
// initialize handshake, ping, tools/list and tools/call (the calls go to the Bridge; a call waits for the main thread and
// keeps the client's timeout alive with progress notifications). Written against spec revision 2025-06-18 and also
// answers the 2025-03-26 / 2024-11-05 / 2025-11-25 handshakes by echoing the version the client asked for.
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "agent/Bridge.hpp"

namespace ou::agent {

class McpConnection {
public:
    // `fd`: the authenticated socket. `send` overrides how a line goes out (tests); the default writes to the fd.
    McpConnection(Bridge& bridge, int fd, std::function<bool(const std::string&)> send = nullptr);
    ~McpConnection();
    void serve(); // reads lines until the peer closes; returns after every call of this connection ended

    // One incoming message (tests call it directly). Responses / notifications go out through `send`.
    void handle(const std::string& line);
    void join(); // waits for the calls in flight

    static const char* const kVersions[];

private:
    void reply(const Json& id, Json result);
    void replyError(const Json& id, int code, const std::string& message);
    void emit(const Json& message);
    void callTool(const Json& id, const Json& params);
    Bridge& bridge_;
    int fd_;
    std::function<bool(const std::string&)> send_;
    std::mutex writeMutex_, workMutex_;
    std::atomic<bool> peerGone_{false};
    struct Work {
        std::thread thread;
        std::atomic<bool> done{false};
        std::string key; // the JSON-RPC id, dumped
        uint64_t requestId = 0;
    };
    std::vector<std::unique_ptr<Work>> work_;
    std::map<std::string, uint64_t> byRpcId_; // JSON-RPC id (dumped) -> bridge request id, for notifications/cancelled
};

} // namespace ou::agent
