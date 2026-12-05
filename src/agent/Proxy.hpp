// `ou-editor --agent-bridge-stdio`: what an agent CLI launches as its MCP server (docs/agent.md). It connects to the
// editor's session socket named by $OU_AGENT_SOCKET with the token in $OU_AGENT_TOKEN (environment, never arguments:
// `ps` shows those) and copies JSON lines between stdin / stdout and the socket. No display, no game directory.
#pragma once

namespace ou::agent {

// Exit code: 0 the peer or stdin ended, 2 not configured / refused.
int runStdioProxy();

} // namespace ou::agent
