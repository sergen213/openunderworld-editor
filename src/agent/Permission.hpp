// The agent's permission model (docs/agent.md). Every tool call is classified (by the tool and its arguments), then the
// mode decides: allow, ask the user, or refuse.
//
//   Read         probes, screenshots, the log, listing and reading project files
//   View         moves what the user sees, never project data: camera, selection, panels, Play / Pause / Stop
//   Mutate       changes the project (an edit command / step): one undo entry per agent turn
//   Destructive  cannot be undone or leaves the project: Save, close / open project, deleting files, overwriting a file
//   Forbidden    never available to the agent (raw key / mouse input, quitting, the user's own prompts, ...)
#pragma once

#include <set>
#include <string>

namespace ou::agent {

enum class Mode { ReadOnly, Ask, Auto };
enum class Class { Read, View, Mutate, Destructive, Forbidden };

const char* modeName(Mode m);
const char* className(Class c);
bool parseMode(const std::string& s, Mode& out); // "read-only" | "ask" | "auto"

struct Verdict {
    enum class Kind { Allow, Ask, Deny } kind = Kind::Deny;
    std::string why; // Deny: told to the agent
};

// What "Allow for this chat" granted so far: "mutate" (every Mutate call) and exact "<tool>:<target>" keys for Destructive ones.
struct Grants {
    std::set<std::string> keys;
    void clear() { keys.clear(); }
};

// `grantKey`: the exact key of a Destructive call (tool plus target).
Verdict decide(Mode mode, Class cls, const Grants& grants, const std::string& grantKey);
// The key "Allow for this chat" stores for the class.
inline std::string grantFor(Class cls, const std::string& grantKey) { return cls == Class::Destructive ? grantKey : "mutate"; }

} // namespace ou::agent
