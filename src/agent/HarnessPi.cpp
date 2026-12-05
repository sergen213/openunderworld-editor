// pi: `pi -p --mode json` (the same JSON events as omp). The bridge: `--mcp-config <file>` (pi's MCP extension reads that
// file in addition to your own ~/.pi/agent/mcp.json, which stays untouched; pi cannot be limited to ONE server, so
// your other MCP servers are visible to it too). pi reaches MCP tools through one proxy tool, the adapter unwraps it.
// "Editor tools only" = --no-builtin-tools; Full access leaves pi's own tools on. Follow-up: --session <id> (sessions live in a
// scratch folder of this run). Model: --model provider/id[:thinking].
#include "agent/Harness.hpp"

namespace ou::agent {
namespace {

std::string build(const Settings& s, const Turn& t, Spawn& out) {
    const auto dir = harness::scratch(t);
    for (const char* a : {"--mode", "json", "-p", "--no-approve", "--mcp-config"}) out.argv.push_back(a);
    out.argv.push_back(t.mcpConfig.string());
    out.argv.push_back("--session-dir"), out.argv.push_back((dir / "sessions").string());
    if (!t.resumeId.empty()) out.argv.push_back("--session"), out.argv.push_back(t.resumeId);
    if (!t.briefing.empty()) out.argv.push_back("--append-system-prompt"), out.argv.push_back(t.briefing.string());
    if (!s.fullAccess) out.argv.push_back("--no-builtin-tools");
    if (!s.model.empty()) out.argv.push_back("--model"), out.argv.push_back(s.model);
    for (const std::string& a : s.args) out.argv.push_back(a);
    out.argv.push_back("--");
    for (const auto& p : harness::writeImages(t)) out.argv.push_back("@" + p.string());
    out.argv.push_back(t.text);
    return "";
}

} // namespace

const Harness kPiHarness = {"pi", "pi", "pi", false, "auth check", "--mcp-config <file> (your pi config is not touched); follow-up: --session", build,
                            [](const std::string& l, std::vector<Event>& o) { harness::parsePiFamily(l, o); }};

} // namespace ou::agent
