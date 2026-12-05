// OpenAI Codex CLI: `codex exec --json` prints one JSON event per line. The bridge goes in as -c mcp_servers.ou-editor.*
// overrides for this run only (~/.codex/config.toml is not touched); the token reaches the proxy through `env_vars` (the
// variable's NAME is on the command line, never its value). Follow-up: `codex exec resume <thread id>`. Codex always has its
// own shell tool: "Editor tools only" runs it in the read-only sandbox, Full access in workspace-write.
// There is no system-prompt flag, so the briefing is the start of the first message. Images: -i <file>.
#include "agent/Harness.hpp"

namespace ou::agent {
using Json = nlohmann::json;
using harness::event;

namespace {

std::string quote(const std::string& s) { return Json(s).dump(); } // a TOML basic string is the same as a JSON string here

std::string build(const Settings& s, const Turn& t, Spawn& out) {
    out.argv.push_back("exec");
    for (const char* a : {"--json", "--skip-git-repo-check"}) out.argv.push_back(a);
    out.argv.push_back("-C"), out.argv.push_back(t.cwd.string());
    out.argv.push_back("-s"), out.argv.push_back(s.fullAccess ? "workspace-write" : "read-only");
    for (const std::string& c : {"mcp_servers.ou-editor.command=" + quote(t.proxy), std::string("mcp_servers.ou-editor.args=[\"--agent-bridge-stdio\"]"),
                                 std::string("mcp_servers.ou-editor.env_vars=[\"OU_AGENT_SOCKET\",\"OU_AGENT_TOKEN\"]")})
        out.argv.push_back("-c"), out.argv.push_back(c);
    if (!s.model.empty()) out.argv.push_back("-m"), out.argv.push_back(s.model);
    for (const auto& p : harness::writeImages(t)) out.argv.push_back("-i"), out.argv.push_back(p.string());
    for (const std::string& a : s.args) out.argv.push_back(a);
    if (!t.resumeId.empty()) out.argv.push_back("resume"), out.argv.push_back(t.resumeId);
    out.argv.push_back("--");
    out.argv.push_back((t.resumeId.empty() && !t.briefingText.empty() ? t.briefingText + "\n\n---\n\n" : std::string()) + t.text);
    return "";
}

void parse(const std::string& line, std::vector<Event>& out) {
    using K = Event::Kind;
    Json j = Json::parse(line, nullptr, false);
    if (!j.is_object()) return out.push_back(event(K::Stderr, line));
    const std::string type = j.value("type", "");
    if (type == "thread.started") {
        if (j.value("thread_id", Json()).is_string()) out.push_back(event(K::SessionId, j["thread_id"].get<std::string>()));
    } else if (type == "item.started" || type == "item.completed") {
        const Json& it = j.contains("item") ? j["item"] : Json();
        const std::string it_type = it.value("type", "");
        const bool done = type == "item.completed";
        if (it_type == "agent_message" && done) out.push_back(event(K::Text, it.value("text", "")));
        else if (it_type == "mcp_tool_call" || it_type == "command_execution") {
            const bool mcp = it_type == "mcp_tool_call";
            if (!done) {
                Event e = event(K::ToolUse);
                e.id = it.value("id", ""), e.name = mcp ? it.value("tool", "") : "shell";
                e.input = mcp ? (it.contains("arguments") ? it["arguments"] : Json::object()) : Json{{"command", it.value("command", "")}};
                out.push_back(std::move(e));
            } else {
                Event e = event(K::ToolResult);
                e.id = it.value("id", "");
                if (mcp) {
                    const bool failed = it.value("status", "") == "failed" || (it.contains("error") && !it["error"].is_null());
                    e.isError = failed;
                    if (it.contains("result") && it["result"].is_object() && it["result"].contains("content")) harness::resultContent(it["result"]["content"], e);
                    // Codex turns a result with an image into ONE text block holding the result's JSON: unwrap it.
                    if (e.images.empty() && e.text.rfind("{\"content\":[", 0) == 0)
                        if (Json inner = Json::parse(e.text, nullptr, false); inner.is_object() && inner.contains("content")) e.text.clear(), harness::resultContent(inner["content"], e);
                    if (failed && e.text.empty()) e.text = it.contains("error") && it["error"].is_object() ? it["error"].value("message", "tool failed") : "tool failed";
                } else e.text = it.value("aggregated_output", ""), e.isError = it.value("exit_code", 0) != 0;
                out.push_back(std::move(e));
            }
        }
        // other items ("error" notices such as the skills budget, reasoning) are not shown
    } else if (type == "turn.completed") out.push_back(event(K::TurnDone));
    else if (type == "turn.failed" || type == "error") {
        const Json& m = type == "turn.failed" && j.contains("error") ? j["error"] : j;
        out.push_back(event(K::Error, m.value("message", Json()).is_string() ? m["message"].get<std::string>() : "the agent failed"));
        out.push_back(event(K::TurnDone)); // the turn is over (the error is already shown)
    }
}

} // namespace

const Harness kCodexHarness = {"codex", "Codex", "codex", false, "login status",
                               "-c mcp_servers.ou-editor.* for this run (your config.toml is not touched), token via env_vars; follow-up: exec resume", build, parse};

} // namespace ou::agent
