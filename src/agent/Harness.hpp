// One agent CLI = one Harness (docs/agent.md "Harnesses"): how to start it for a message (arguments, how the bridge's MCP
// server reaches it, how a follow-up resumes the conversation, which tools it may use) and how to read its streaming output.
// To add a CLI: copy HarnessCodex.cpp (a short one), fill the struct, add it to harnesses() in Harness.cpp.
// Every harness runs ONE process per user message; Stop kills the process group; a follow-up resumes by session id.
// None of them ever modifies the CLI's own global settings: the bridge's MCP entry goes in a per-run flag or a scratch
// folder (Turn::mcpConfig + ".d"), which is removed with the agent session.
#pragma once

#include "agent/Session.hpp"

namespace ou::agent {

struct Harness {
    const char* id;           // the "backend" preference: claude | omp | pi | codex | generic | mock
    const char* label;        // shown in the panel
    const char* command;      // default executable ("" = the user must set it)
    bool hidden;              // not offered in the panel (mock)
    const char* loginProbe;   // arguments after the command; exit status 0 = logged in ("" = cannot tell)
    const char* setup;        // one line: how the bridge is handed over / what to know
    std::string (*build)(const Settings&, const Turn&, Spawn&); // "" = ok, else why not
    void (*parse)(const std::string& line, std::vector<Event>& out);
};

extern const Harness kClaudeHarness, kMockHarness, kOmpHarness, kPiHarness, kCodexHarness, kGenericHarness; // one per HarnessX.cpp
const std::vector<const Harness*>& harnesses();
const Harness* findHarness(const std::string& id); // nullptr: unknown

struct HarnessStatus {
    enum class State : uint8_t { NotFound, LoggedIn, NotLoggedIn, Unknown } state = State::Unknown;
    std::string path;   // where the command was found
    std::string detail; // one line
};
// Looks the command up on PATH and runs the login probe (at most 5 s). Blocks: call it off the UI thread.
HarnessStatus detectHarness(const Harness& h, const std::string& command);

namespace harness { // shared by the adapters
std::string replaceAll(std::string s, const std::string& from, const std::string& to);
void baseEnv(const Settings& s, const Turn& t, Spawn& out); // filtered environment + the bridge's variables
std::string toolName(const std::string& name);              // "mcp__ou-editor__x" / "mcp__ou_editor__x" / "mcp__ou_editor_x" -> "x"
// Per-run scratch folder (Turn::mcpConfig + ".d"), created on demand.
std::filesystem::path scratch(const Turn& t);
// Writes the attached images there (a CLI that takes files); returns their paths.
std::vector<std::filesystem::path> writeImages(const Turn& t);
// MCP result content (blocks of text / image, or a string) -> e.text / e.images.
void resultContent(const nlohmann::json& content, Event& e);
Event event(Event::Kind k, std::string text = {});
// omp and pi share one JSONL event stream (--mode json).
void parsePiFamily(const std::string& line, std::vector<Event>& out);
} // namespace harness

} // namespace ou::agent
