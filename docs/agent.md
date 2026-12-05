# Agent bridge

An AI agent CLI (Claude Code, omp, codex, any MCP client) can look at the editor and change the level through the editor's
own commands. Nothing is open until you start it, and nothing outside the open project can be written.

## Start a session

1. **Agent > Start Session** (or the command palette: `agent.session-start`). The Log prints the path of the session's MCP
   config file (`$XDG_RUNTIME_DIR/ou-editor/agent-<pid>-<id>.mcp.json`, mode 0600: it holds the session token).
2. Point the agent CLI at it:
   * Claude Code: `claude --mcp-config <that file>`
   * codex: add to `config.toml`: `[mcp_servers.ou-editor]`, `command` and `args` from the file, `[mcp_servers.ou-editor.env]`
     with `OU_AGENT_SOCKET` and `OU_AGENT_TOKEN`
   * omp: `o2ctl mcp mount ou-editor --env OU_AGENT_SOCKET=... --env OU_AGENT_TOKEN=... -- <ou-editor> --agent-bridge-stdio`
3. **Agent > End Agent Session** removes the socket, the token and the file; calls in flight end.

How it is kept private: the socket is a Unix domain socket (never a TCP port) in a 0700 folder, file mode 0600, and only
connections of your own user are served. The first line of every connection must carry the random session token (a
connection with a wrong token is closed and counted). `ou-editor --agent-bridge-stdio` reads the socket path and token from
its environment (not its arguments, which `ps` shows) and copies lines between stdio and the socket.

## What the agent can do

| Tool | Does |
|---|---|
| `editor_describe_state` | mode, level, project, selection, camera, history, open panels |
| `editor_list_commands` / `editor_run_command` | the command registry (menus and shortcuts) |
| `editor_step` / `editor_help` | the editor's test-step vocabulary run live (`docs/ARCHITECTURE.md` §9; `editor_help` prints it); waits until the editor settled, level loads included |
| `editor_probe` | the probes (values of editor and engine state) |
| `viewport_screenshot` | PNG of the viewport, a panel or the window, as an MCP image (`maxWidth` 256..2048) |
| `log_tail` | the Log (which includes the agent's own calls) or the Console output |
| `list_levels`, `open_level` | the game's levels, loading one |
| `project_files` | list / read / write text files inside the open project folder |
| `editor_undo`, `editor_redo` | history |
| `play_start`, `play_stop`, `play_pause`, `play_step` | Simulate / Play control (the agent cannot press game keys) |

Not available to the agent: raw `key` / `mouse` steps, the `command` and `screenshot` steps (use the tools), `prompt`
(your own questions), `quit-event`, `crash`, `content-write`, the `agent.*` commands, opening the file manager.

## Permissions

| Mode | Behaviour |
|---|---|
| Read only | probes, screenshots, log, project file reads, and moving what you see (camera, selection, panels, Play / Pause / Stop). Any change is refused with a reason. |
| **Ask** (default) | each change opens a prompt: *Allow once* / *Allow changes for the chat* / *Deny* |
| Auto | changes are applied without asking |

Always asks, in Ask and Auto: saving (`file.save*`), closing / opening / creating a project, reverting a level, deleting
files or imported meshes, importing a level file, and **overwriting** an existing project file (*Allow this for the chat*
remembers only that exact action). Change the mode with `agent.mode-*` (Agent menu); it is kept as `/agent/mode`.

Hard rules: the game folder is read-only (projects cannot live in it); `project_files` walks every path one component at a
time without following links (`..`, absolute paths and symlinks are refused), cannot write `project.json`, `levels/`,
`.autosave/`, `.cache/`, `.git/` or `*.bak`, and cannot read `.git/`, `.env*`, keys or files named like secrets; probes that
read a file by name are refused; steps that take a file or path are confined to the project folder.

## One turn = one undo entry

Everything the agent changes between two user messages is folded into ONE History entry named `Agent: <first words of the
message>`; one Ctrl+Z takes the turn back and Ctrl+Y puts it back. If you edit by hand in the middle of a turn, the agent's
next change starts a new entry. Every call is listed in the Log (`ou-editor: agent: <tool> <what> [status] <summary>`) and
kept in the bridge's transcript.

## Stop, Pause, limits

* **Stop** (`agent.stop`, Ctrl+Shift+Esc): queued and running calls end with an error, an open question closes, the rest of
  the turn is refused; the next user message continues.
* **Pause** (`agent.pause`): the next call is held until you resume.
* Limits per turn (default 200 calls, 100 changes) and per minute (240 calls), preferences `/agent/maxCallsPerTurn`,
  `/agent/maxMutationsPerTurn`, `/agent/maxCallsPerMinute`. A call over a limit is refused with a message telling the agent to
  stop and report.

## Testing

`agent-*` editor-test steps and `agent.*` probes (EditorTestAgent.cpp) drive the bridge from a scenario
(`tests/editor/agent_bridge.json`, OpenGL and Vulkan). `editor_agent_external_*` runs a live session and
`tests/agent/mcp_client.py`, which launches the session's own MCP config command like an agent CLI. GTest:
`ou_agent_tests` (project file confinement, permissions, limits, MCP over the real socket), `HistoryCollapse`,
`AgentClasses`.
