// The mock agent CLI of the editor's tests (docs/agent.md "Testing"): speaks Claude Code's headless stream-json protocol
// (one user message on stdin, events on stdout) and makes its tool calls over the real bridge socket as MCP, so the Agent
// panel and the whole path to the editor are tested without a network, an API key or a model.
//
// The user's message is the script: a JSON array of steps, run in order:
//   {"say": "text"}                      the agent says it (streamed in two pieces, then the full message)
//   {"tool": "editor_step", "args": {}}  a tool call: the card appears, the call is made, its result comes back
//   {"sleep": 200}                       milliseconds    |   {"hang": true}  never ends (the user presses Stop)
//   {"fail": "why"}                      exits with status 3 after writing `why` to stderr
// Any other message is answered with one line: "mock: <message>" plus what came with it (image blocks, --resume).
// Arguments it reads: --mcp-config FILE (the bridge), --resume ID; the rest of Claude Code's flags are ignored.
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#include <nlohmann/json.hpp>

#include "agent/Socket.hpp"

using Json = nlohmann::json;

namespace {

void emit(const Json& j) {
    const std::string s = j.dump() + "\n";
    if (::write(1, s.data(), s.size()) < 0) std::_Exit(1);
}

struct Bridge {
    int fd = -1;
    std::unique_ptr<ou::agent::LineReader> in;
    int next = 0;
    Json rpc(const std::string& method, Json params) {
        const int id = ++next;
        ou::agent::writeAll(fd, Json({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", std::move(params)}}).dump() + "\n");
        std::string line;
        while (in->readLine(line, 64u << 20)) {
            Json j = Json::parse(line, nullptr, false);
            if (j.is_object() && j.value("id", 0) == id) return j;
        }
        return Json::object();
    }
};

} // namespace

int main(int argc, char** argv) {
    std::string config, resume;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--mcp-config" && i + 1 < argc) config = argv[++i];
        else if (a == "--resume" && i + 1 < argc) resume = argv[++i];
    }
    std::string line, text;
    int images = 0;
    size_t imageBytes = 0;
    if (std::getline(std::cin, line)) {
        const Json m = Json::parse(line, nullptr, false);
        if (m.is_object() && m.contains("message"))
            for (const Json& b : m["message"].value("content", Json::array())) {
                if (b.value("type", "") == "text") text += b.value("text", "");
                if (b.value("type", "") == "image") ++images, imageBytes += b["source"].value("data", "").size();
            }
    }
    const std::string session = resume.empty() ? "mock-session-" + std::to_string(::getpid()) : resume;
    emit({{"type", "system"}, {"subtype", "init"}, {"session_id", session}, {"tools", Json::array()}});

    Json script = Json::parse(text, nullptr, false);
    if (!script.is_array()) {
        std::string say = "mock: " + text;
        if (images) say += " [" + std::to_string(images) + " image(s), " + std::to_string(imageBytes) + " base64 bytes]";
        if (!resume.empty()) say += " [resumed " + resume + "]";
        script = Json::array({{{"say", say}}});
    }

    Bridge bridge;
    const auto connect = [&]() -> std::string {
        if (bridge.fd >= 0) return "";
        std::ifstream f(config);
        const Json c = Json::parse(f, nullptr, false);
        if (!c.is_object() || !c.contains("mcpServers")) return "no readable --mcp-config";
        const Json& env = c["mcpServers"]["ou-editor"]["env"];
        std::string err;
        bridge.fd = ou::agent::connectAndAuth(env.value("OU_AGENT_SOCKET", ""), env.value("OU_AGENT_TOKEN", ""), err);
        if (bridge.fd < 0) return "cannot connect to the editor: " + err;
        bridge.in = std::make_unique<ou::agent::LineReader>(bridge.fd);
        bridge.rpc("initialize", {{"protocolVersion", "2025-06-18"}, {"capabilities", Json::object()}, {"clientInfo", {{"name", "mock-agent"}, {"version", "1"}}}});
        ou::agent::writeAll(bridge.fd, Json({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}).dump() + "\n");
        return "";
    };

    int calls = 0;
    for (const Json& step : script) {
        if (step.contains("say")) {
            const std::string s = step["say"].get<std::string>();
            const size_t half = s.size() / 2;
            for (const std::string& piece : {s.substr(0, half), s.substr(half)})
                if (!piece.empty()) emit({{"type", "stream_event"}, {"event", {{"type", "content_block_delta"}, {"index", 0}, {"delta", {{"type", "text_delta"}, {"text", piece}}}}}});
            emit({{"type", "assistant"}, {"message", {{"role", "assistant"}, {"content", Json::array({{{"type", "text"}, {"text", s}}})}}}});
        } else if (step.contains("tool")) {
            const std::string id = "toolu_" + std::to_string(++calls), name = step["tool"].get<std::string>();
            const Json args = step.value("args", Json::object());
            emit({{"type", "assistant"}, {"message", {{"role", "assistant"}, {"content", Json::array({{{"type", "tool_use"}, {"id", id}, {"name", "mcp__ou-editor__" + name}, {"input", args}}})}}}});
            Json content = Json::array();
            bool isError = false;
            if (const std::string why = connect(); !why.empty()) content.push_back({{"type", "text"}, {"text", why}}), isError = true;
            else {
                const Json r = bridge.rpc("tools/call", {{"name", name}, {"arguments", args}});
                if (r.contains("result")) {
                    isError = r["result"].value("isError", false);
                    for (const Json& c : r["result"].value("content", Json::array())) {
                        if (c.value("type", "") == "image") content.push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", c.value("mimeType", "image/png")}, {"data", c.value("data", "")}}}});
                        else content.push_back(c);
                    }
                } else content.push_back({{"type", "text"}, {"text", r.dump()}}), isError = true;
            }
            emit({{"type", "user"}, {"message", {{"role", "user"}, {"content", Json::array({{{"type", "tool_result"}, {"tool_use_id", id}, {"content", content}, {"is_error", isError}}})}}}});
        } else if (step.contains("sleep")) {
            std::this_thread::sleep_for(std::chrono::milliseconds(step["sleep"].get<int>()));
        } else if (step.value("hang", false)) {
            for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
        } else if (step.contains("fail")) {
            std::cerr << step["fail"].get<std::string>() << "\n";
            return 3;
        }
    }
    emit({{"type", "result"}, {"subtype", "success"}, {"is_error", false}, {"result", "done"}, {"session_id", session}});
    return 0;
}
