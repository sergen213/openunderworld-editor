# Agent bridge and the AI Agent panel

An AI agent CLI (Claude Code, omp, codex, any MCP client) can look at the editor and change the level through the editor's
own commands. Nothing is open until you start it, and nothing outside the open project can be written.

Two ways in: **chat inside the editor** (the AI Agent panel below: it starts the CLI for you), or **start a session** and
point a CLI you run yourself at it (the rest of this page).

## The AI Agent panel

*Window > AI Agent*, or the *AI Assist* layout (*Window > Layout*). Agent commands are in the *Agent* menu and the command
palette. Open or create a project first: the agent changes the project's levels.

1. Type a message and press **Enter** (**Shift+Enter** is a new line). The first time, a dialog explains what the agent can do
   and that your messages and screenshots go to the provider your CLI is logged in to (Claude Code: Anthropic); the editor
   stores no keys.
2. The status line reads *idle*, *thinking*, *running tool* or *waiting for you* (a permission question is open).
3. The transcript shows your messages, the agent's words as they stream in, a **card per tool call** (name, result, the
   arguments when you open it, **screenshot thumbnails**) and the **permission question inline** (*Allow once* / *Allow
   changes for the chat* / *Deny*). With the panel closed the question is the editor's modal dialog instead.
4. **Attach viewport** (also *Settings > Attach the viewport to every message*): the current viewport screenshot and your
   selection are sent with the message, so "this one" and "too dark" mean what you see.
5. After an answer: **Looks right**, **Undo that**, **Try again** send canned follow-ups.
6. **Stop** (button, or Shift+Esc, also while the chat box has the keyboard) cancels the calls in flight and ends the CLI at once ("Stopped."). **Pause** holds
   the next call. **New chat** starts a fresh conversation. The mode box is Read only / Ask / Auto (see Permissions).

Every message is one agent turn = ONE undo entry `Agent: <first words>` (Ctrl+Z once undoes it all).

**Saved chat:** the transcript (text only: no screenshots, no tokens; tool results cut to 4000 characters; the last 400
items) is written after every turn to `<project>/.oueditor/agent-chat.json` (temp file, read back, swapped in) and restored
when the project opens. *New chat* removes it. The agent cannot read or write `.oueditor/`.

### Harnesses (panel Settings, preferences `/agent/*`)

The panel works with any of these agent CLIs; the chat looks the same. Pick one under *Agent*. The panel looks for each
command on `PATH` and asks it whether it is logged in (shown as *found, logged in* / *found, but not logged in* / *not
found*; *Check again* repeats it). The editor stores no keys: every CLI uses its own login. Command, extra arguments and
model are remembered per harness; an empty model means the CLI's own default (otherwise `--model` / `-m` is passed through).
**Nothing in a CLI's own global settings is ever modified:** the editor's MCP server is handed over by a per-run flag or a
scratch folder (`<socket folder>/agent-<pid>-<id>.mcp.json.d`, removed with the session).

| Harness | Command | Editor's MCP server is handed over by | Follow-up message | "Editor tools only" | Output read from |
|---|---|---|---|---|---|
| **Claude Code** | `claude` | `--mcp-config <file> --strict-mcp-config` | `--resume <session id>` | `--tools= --allowedTools=mcp__ou-editor` | `--output-format stream-json --include-partial-messages` (message on stdin as a stream-json line, images as image blocks) |
| **omp** | `omp` | `.mcp.json` in a scratch folder that is omp's working directory, `--only-mcp ou-editor`, `--config` overlay `tools.commands: false` (the editor's tools are plain tool calls) | `--resume <session id>` (sessions in the scratch folder) | `--tools ""` (no built-in tools) | `-p --mode json`; images as `@file` |
| **pi** | `pi` | `--mcp-config <file>` (the flag of pi's MCP extension, e.g. `pi-mcp-adapter`; pi reaches MCP tools through one proxy tool, the adapter unwraps it) | `--session <session id>` | `--no-builtin-tools` | `-p --mode json`; images as `@file` |
| **Codex** | `codex` | `-c mcp_servers.ou-editor.command/args/env_vars=...` for this run only; the token goes by `env_vars` (its NAME), never on the command line | `codex exec resume <thread id>` | `-s read-only` (Codex always has a shell; *Full access* = `-s workspace-write`) | `exec --json`; images `-i file` |
| **Other CLI** (generic) | you set it | you do it, see below | whatever your arguments do | n/a | stdout lines are the answer; no tool cards from the CLI (the editor's call log makes them) |
| mock (tests) | `ou_mock_agent` | the claude protocol, scripted tool calls over the real bridge socket | | | |

*Full access (files + shell)* is an explicit opt-in behind a warning for every harness except generic: the CLI's own file and
shell tools stay on (Claude: `--allowedTools=mcp__ou-editor,Read,Edit,Write,Bash,Glob,Grep`; omp, pi: no tool restriction,
omp keeps asking per its approval mode). The editor's permission modes do NOT cover those tools.

One process runs per message (never blocking a frame; its stdout/stderr are read on a worker thread). **Stop** kills the whole
process group (SIGTERM, SIGKILL after 1.5 s); the next message resumes the CLI's conversation by session id. The CLI also dies
with the editor. Only a short list of environment variables reaches it (`PATH`, `HOME`, `XDG_*`, locale, proxy settings,
certificates) plus the names you list under *Pass-through env names* (values are never stored), for example `OPENAI_API_KEY`
for a Codex configured with an API key, or `CODEX_HOME`.

Setup notes (what was seen on the real CLIs, versions claude 2.x, omp 19.4, pi 1.7, codex-cli 0.166):

- **pi** needs an MCP extension that provides `--mcp-config` (the `pi-mcp-adapter` package here). Pi's own built-in MCP reads
  only `~/.pi/agent/mcp.json` and did not reliably show a server in a one-shot print run, so the adapter does not use it. pi
  also loads your own extensions and MCP servers; they are visible to the model (you may see their tools in the cards).
  Without the flag, pi ends with `Unknown option: --mcp-config`, which the chat shows.
- **omp** loads only the `ou-editor` MCP server, no extensions, skills or rules.
- **Codex** installed with a custom `config.toml` provider may need `OPENAI_API_KEY` (or the key variable it names) in
  *Pass-through env names*; the chat then shows the CLI's own message ("Missing environment variable") until you do.
  Codex sends images from tools as JSON text; the adapter unwraps that, so screenshots still show as thumbnails.
- **Claude Code** runs your usual user-level hooks (SessionStart etc.) because they belong to its login/session setup.
- To add a CLI: copy `src/agent/HarnessCodex.cpp` (one file: the `Harness` struct, `build` = arguments + how the bridge is handed
  over, `parse` = one output line to events), register it in `harnesses()` in `Harness.cpp`, add its recorded transcript under
  `tests/agent/transcripts/` (`OU_AGENT_TRANSCRIPT=<file>` makes the editor keep the CLI's raw output lines) and a test in
  `tests/agent/test_harness.cpp`.

**ACP (Agent Client Protocol), possible follow-up, not built.** Probed on this machine: `omp acp` answers `initialize` (protocol 1;
`loadSession`, session resume / fork / close, images, embedded context, `mcpCapabilities` http + sse, `steering`); `claude` and
`codex` have no ACP mode of their own (the `claude-code-acp` / `codex-acp` wrappers are separate npm packages, not installed
here, not fetched); pi has only `--mode rpc|json`. An ACP adapter needs a long-lived bidirectional JSON-RPC client
(`session/new` with `mcpServers`, `session/prompt` + `session/update` stream, `session/request_permission`, `session/cancel`),
unlike the one-process-per-message adapters above, so it was not added: the per-CLI adapters already stream, resume and stop
on all four CLIs. If added, it would be one more `Harness` for omp (and wrappers), the per-CLI ones staying as fallbacks.

**Other CLI (generic).** A process per message: you give the arguments with placeholders `{prompt}` (else the message goes to
stdin), `{mcp_config}`, `{briefing}`, `{socket}`, `{token}`, `{proxy}`, `{cwd}`; stdout lines are the answer. Also in its
environment: `OU_AGENT_SOCKET`, `OU_AGENT_TOKEN`, `OU_AGENT_MCP_CONFIG`, `OU_AGENT_BRIEFING`. The CLI must reach the bridge itself
(an MCP server entry running `{proxy} --agent-bridge-stdio` with those two variables, as in `{mcp_config}`).

The briefing (what the editor is, the live tool list, the rules: look first, screenshot after every change, keep edits small,
ask when unsure, never touch the game folder) is generated into the socket folder per session; the full vocabulary is
`editor_help`, the MCP resource `ou-editor://reference` and [agent-reference.md](agent-reference.md) (generated by
`ou-editor --agent-reference`, checked by ctest).

Preferences: harness (`/agent/backend`), per harness command / extra arguments / model (`/agent/h/<id>/...`), pass-through
env names, full access, attach viewport, max steps per turn (`/agent/maxCallsPerTurn`), mode (`/agent/mode`), consent
(`/agent/consent`).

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
| `editor_list_instances` | finds objects: filters unit, text (name / type / label), objectId, category (Prop, Trigger, Enemy, Light, Water, Pickup, Door, Checkpoint, ...), selected, layer, tag, `near` {point \| "camera" \| "selection", radius} (nearest first, with distance); keys like `l2_cliffclimb/intro:3831`; at most 200 per call, `offset` pages |
| `editor_instance_info` | one object by key: the Details panel's values (positions in world and unit frame, rotation, scale, flags, intro script, bounds, label / layer / tags, a light's values) |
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

* **Stop** (`agent.stop`, Shift+Esc): queued and running calls end with an error, an open question closes, the rest of
  the turn is refused; the next user message continues.
* **Pause** (`agent.pause`): the next call is held until you resume.
* Limits per turn (default 200 calls, 100 changes) and per minute (240 calls), preferences `/agent/maxCallsPerTurn`,
  `/agent/maxMutationsPerTurn`, `/agent/maxCallsPerMinute`. A call over a limit is refused with a message telling the agent to
  stop and report.

## Testing

`agent-*` / `chat-*` editor-test steps and `agent.*` / `chat.*` probes (EditorTestAgent.cpp) drive the bridge and the chat from
scenarios (`tests/editor/agent_bridge.json`, `tests/editor/agent_chat.json`: the mock agent, consent, Ask / Deny inline, one undo,
Stop, saved chat; OpenGL and Vulkan). `editor_agent_external_*` runs a live session and
`tests/agent/mcp_client.py`, which launches the session's own MCP config command like an agent CLI. GTest:
`ou_agent_tests` (project file confinement, permissions, limits, MCP over the real socket), `HistoryCollapse`,
`AgentClasses`.
