// Claude Code, headless: `claude -p --input-format stream-json --output-format stream-json`. The bridge goes in with
// --mcp-config <file> --strict-mcp-config (the user's own MCP servers and settings are left alone, nothing is written to
// them); the message is a stream-json user line on stdin (image blocks included); a follow-up is --resume <session id>;
// "Editor tools only" = --tools= (none of Claude Code's own) + --allowedTools=mcp__ou-editor. The mock agent used by the
// automated tests speaks the same protocol.
#include "agent/Harness.hpp"

namespace ou::agent {
using Json = nlohmann::json;
using harness::event;

namespace {

Json userLine(const Turn& t) {
    Json content = Json::array();
    content.push_back({{"type", "text"}, {"text", t.text}});
    for (const ChatImage& i : t.images) content.push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", i.mime}, {"data", i.base64}}}});
    return {{"type", "user"}, {"message", {{"role", "user"}, {"content", content}}}};
}

std::string build(const Settings& s, const Turn& t, Spawn& out) {
    for (const char* a : {"-p", "--input-format", "stream-json", "--output-format", "stream-json", "--include-partial-messages", "--verbose", "--mcp-config"})
        out.argv.push_back(a);
    out.argv.push_back(t.mcpConfig.string());
    out.argv.push_back("--strict-mcp-config");
    if (!t.briefing.empty()) out.argv.push_back("--append-system-prompt-file"), out.argv.push_back(t.briefing.string());
    if (s.fullAccess) out.argv.push_back("--allowedTools=mcp__ou-editor,Read,Edit,Write,Bash,Glob,Grep");
    else out.argv.push_back("--tools="), out.argv.push_back("--allowedTools=mcp__ou-editor");
    if (!s.model.empty()) out.argv.push_back("--model"), out.argv.push_back(s.model);
    if (!t.resumeId.empty()) out.argv.push_back("--resume"), out.argv.push_back(t.resumeId);
    for (const std::string& a : s.args) out.argv.push_back(a);
    out.stdinData = userLine(t).dump() + "\n";
    return "";
}

void parse(const std::string& line, std::vector<Event>& out) {
    Json j = Json::parse(line, nullptr, false);
    if (!j.is_object()) return out.push_back(event(Event::Kind::Stderr, line)); // not protocol: a stray log line of the CLI
    const std::string type = j.value("type", "");
    if (type == "system") {
        if (j.value("subtype", "") == "init" && j.value("session_id", Json()).is_string()) out.push_back(event(Event::Kind::SessionId, j["session_id"].get<std::string>()));
    } else if (type == "stream_event") {
        const Json& ev = j.contains("event") ? j["event"] : Json();
        if (ev.value("type", "") == "content_block_delta" && ev.contains("delta") && ev["delta"].value("type", "") == "text_delta")
            out.push_back(event(Event::Kind::TextDelta, ev["delta"].value("text", "")));
    } else if (type == "assistant" || type == "user") {
        const Json& m = j.contains("message") ? j["message"] : Json();
        if (!m.is_object() || !m.contains("content") || !m["content"].is_array()) return;
        for (const Json& b : m["content"]) {
            const std::string bt = b.value("type", "");
            if (type == "assistant" && bt == "text") out.push_back(event(Event::Kind::Text, b.value("text", "")));
            else if (type == "assistant" && bt == "tool_use") {
                Event e = event(Event::Kind::ToolUse);
                e.id = b.value("id", ""), e.name = harness::toolName(b.value("name", "")), e.input = b.contains("input") ? b["input"] : Json::object();
                out.push_back(std::move(e));
            } else if (type == "user" && bt == "tool_result") {
                Event e = event(Event::Kind::ToolResult);
                e.id = b.value("tool_use_id", ""), e.isError = b.value("is_error", false);
                harness::resultContent(b.contains("content") ? b["content"] : Json(), e);
                out.push_back(std::move(e));
            }
        }
    } else if (type == "result") {
        Event e = event(Event::Kind::TurnDone, j.value("result", Json()).is_string() ? j["result"].get<std::string>() : std::string());
        e.isError = j.value("is_error", false) || j.value("subtype", "success") != "success";
        e.id = j.value("session_id", "");
        out.push_back(std::move(e));
    }
}

} // namespace

const Harness kClaudeHarness = {"claude", "Claude Code", "claude", false, "auth status",
                                "--mcp-config <file> --strict-mcp-config (your Claude settings are not touched); follow-up: --resume", build, parse};
const Harness kMockHarness = {"mock", "Mock agent (tests)", "", true, "", "the Claude Code protocol, for the automated tests", build, parse};

} // namespace ou::agent
