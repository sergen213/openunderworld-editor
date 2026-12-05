// omp (oh-my-pi): `omp -p --mode json` prints one JSON event per line (omp and pi share it, see parsePiFamily).
// The bridge: omp reads MCP servers from `.mcp.json` in its working directory, so every run gets a scratch folder
// (Turn::mcpConfig + ".d") that holds the bridge's .mcp.json, a --config overlay (tools.commands: false, so the editor's tools
// are plain tool calls) and the session folder; --only-mcp ou-editor leaves your own MCP servers out; ~/.omp is not touched.
// "Editor tools only" = --tools "" (no built-in tools); Full access leaves omp's own tools on (it still asks per its approval mode).
// Follow-up: --resume <session id>. Model: --model (omp's own default otherwise).
#include <sys/stat.h>

#include <fstream>
#include <sstream>

#include "agent/Harness.hpp"

namespace ou::agent {
using Json = nlohmann::json;
using harness::event;

namespace harness {

void parsePiFamily(const std::string& line, std::vector<Event>& out) {
    using K = Event::Kind;
    Json j = Json::parse(line, nullptr, false);
    if (!j.is_object()) return out.push_back(event(K::Stderr, line));
    const std::string type = j.value("type", "");
    if (type == "session") {
        if (j.value("id", Json()).is_string()) out.push_back(event(K::SessionId, j["id"].get<std::string>()));
    } else if (type == "message_update") {
        const Json& a = j.contains("assistantMessageEvent") ? j["assistantMessageEvent"] : Json();
        if (a.value("type", "") == "text_delta") out.push_back(event(K::TextDelta, a.value("delta", "")));
    } else if (type == "message_end") {
        const Json& m = j.contains("message") ? j["message"] : Json();
        if (m.value("role", "") != "assistant") return;
        std::string text;
        if (m.contains("content") && m["content"].is_array())
            for (const Json& b : m["content"])
                if (b.value("type", "") == "text") text += b.value("text", "");
        if (!text.empty()) out.push_back(event(K::Text, text));
        if (m.value("stopReason", "") == "error") out.push_back(event(K::Error, m.value("errorMessage", Json()).is_string() ? m["errorMessage"].get<std::string>() : "the model returned an error"));
    } else if (type == "tool_execution_start" || type == "tool_execution_end") {
        if (j.contains("parentToolCallId")) return; // pi: the proxy's inner call; the outer one is the card
        const std::string raw = j.value("toolName", "");
        if (type == "tool_execution_start") {
            Event e = event(K::ToolUse);
            e.id = j.value("toolCallId", ""), e.name = toolName(raw), e.input = j.contains("args") ? j["args"] : Json::object();
            if (raw == "mcp__ou_editor" && e.input.value("tool", Json()).is_string()) { // pi reaches MCP tools through one proxy tool
                const Json args = e.input.contains("args") ? e.input["args"] : Json::object();
                e.name = e.input["tool"].get<std::string>(), e.input = args.is_string() ? Json::parse(args.get<std::string>(), nullptr, false) : args;
                if (!e.input.is_object()) e.input = Json::object();
            }
            out.push_back(std::move(e));
        } else {
            Event e = event(K::ToolResult);
            e.id = j.value("toolCallId", ""), e.isError = j.value("isError", false);
            if (j.contains("result") && j["result"].is_object() && j["result"].contains("content")) resultContent(j["result"]["content"], e);
            out.push_back(std::move(e));
        }
    } else if (type == "agent_end") out.push_back(event(K::TurnDone));
}

} // namespace harness

namespace {

std::string build(const Settings& s, const Turn& t, Spawn& out) {
    const auto dir = harness::scratch(t);
    {
        std::ifstream in(t.mcpConfig);
        std::stringstream ss;
        ss << in.rdbuf();
        const auto cfg = dir / ".mcp.json";
        std::ofstream(cfg, std::ios::trunc) << ss.str();
        ::chmod(cfg.c_str(), 0600);
        std::ofstream(dir / "omp.yml", std::ios::trunc) << "tools:\n  commands: false\n";
    }
    out.cwd = dir;
    for (const char* a : {"--mode", "json", "-p", "--no-pty", "--no-extensions", "--no-skills", "--no-rules", "--no-context-files", "--only-mcp", "ou-editor", "--config"})
        out.argv.push_back(a);
    out.argv.push_back((dir / "omp.yml").string());
    out.argv.push_back("--session-dir"), out.argv.push_back((dir / "sessions").string());
    if (!t.resumeId.empty()) out.argv.push_back("--resume"), out.argv.push_back(t.resumeId);
    if (!t.briefing.empty()) out.argv.push_back("--append-system-prompt"), out.argv.push_back(t.briefing.string());
    if (s.fullAccess) out.argv.push_back("--add-dir"), out.argv.push_back(t.cwd.string());
    else out.argv.push_back("--tools"), out.argv.push_back("");
    if (!s.model.empty()) out.argv.push_back("--model"), out.argv.push_back(s.model);
    for (const std::string& a : s.args) out.argv.push_back(a);
    out.argv.push_back("--");
    for (const auto& p : harness::writeImages(t)) out.argv.push_back("@" + p.string());
    out.argv.push_back(t.text);
    return "";
}

} // namespace

const Harness kOmpHarness = {"omp", "omp", "omp", false, "", "per-run .mcp.json in a scratch folder + --only-mcp ou-editor (your omp config is not touched); follow-up: --resume", build,
                             [](const std::string& l, std::vector<Event>& o) { harness::parsePiFamily(l, o); }};

} // namespace ou::agent
