// Any other CLI: the user writes the argument list with placeholders ({prompt} {mcp_config} {briefing} {socket} {token} {proxy}
// {cwd}); without {prompt} the message goes to stdin. Every stdout line is a piece of the answer. The CLI must reach the
// bridge itself (an MCP entry that runs `{proxy} --agent-bridge-stdio` with OU_AGENT_SOCKET / OU_AGENT_TOKEN in its
// environment, which this process passes on). No tool cards come from the CLI; the editor shows the bridge's calls.
#include "agent/Harness.hpp"

namespace ou::agent {
using harness::replaceAll;

namespace {

std::string build(const Settings& s, const Turn& t, Spawn& out) {
    const std::string prompt = (t.resumeId.empty() && !t.briefingText.empty() ? t.briefingText + "\n\n" : std::string()) + t.text;
    bool inArgs = false;
    for (const std::string& a : s.args) {
        if (a.find("{prompt}") != std::string::npos) inArgs = true;
        std::string x = replaceAll(a, "{prompt}", prompt);
        x = replaceAll(x, "{mcp_config}", t.mcpConfig.string()), x = replaceAll(x, "{briefing}", t.briefing.string());
        x = replaceAll(x, "{socket}", t.socket), x = replaceAll(x, "{token}", t.token), x = replaceAll(x, "{proxy}", t.proxy);
        x = replaceAll(x, "{cwd}", t.cwd.string());
        out.argv.push_back(std::move(x));
    }
    if (!inArgs) out.stdinData = prompt + "\n";
    return "";
}

void parse(const std::string& line, std::vector<Event>& out) { out.push_back(harness::event(Event::Kind::TextDelta, line + "\n")); }

} // namespace

const Harness kGenericHarness = {"generic", "Other CLI (generic)", "", false, "", "you write the arguments; the CLI reaches the bridge itself", build, parse};

} // namespace ou::agent
