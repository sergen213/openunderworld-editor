#!/usr/bin/env python3
"""A real MCP client of the editor's agent bridge, the way an agent CLI uses it: it reads the session's MCP config file
(the one `agent.session-start` writes), launches the `command` / `args` / `env` in it (`ou-editor --agent-bridge-stdio`)
and speaks JSON-RPC over its stdio.

usage: mcp_client.py EDITOR_PID OUT_DIR   (looks for $XDG_RUNTIME_DIR/ou-editor/agent-<pid>-*.mcp.json)
exit 0: every check held."""
import base64, glob, json, os, subprocess, sys, time

pid, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
run = os.environ.get("XDG_RUNTIME_DIR") or ("/tmp/ou-editor-%d" % os.getuid())
dirs = [os.path.join(run, "ou-editor"), run]
deadline = time.time() + 90
cfg_path = None
while time.time() < deadline and not cfg_path:
    for d in dirs:
        hit = glob.glob(os.path.join(d, "agent-%s-*.mcp.json" % pid))
        if hit:
            cfg_path = hit[0]
    time.sleep(0.2)
if not cfg_path:
    sys.exit("no MCP config for editor %s under %s" % (pid, dirs))
assert oct(os.stat(cfg_path).st_mode & 0o777) == "0o600", "the config file holds the token: it must be 0600"
srv = json.load(open(cfg_path))["mcpServers"]["ou-editor"]


class Client:
    def __init__(self, env_over=None):
        env = dict(os.environ)
        env.update(srv["env"])
        env.update(env_over or {})
        self.p = subprocess.Popen([srv["command"]] + srv["args"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env, text=True, bufsize=1)
        self.n = 0

    def rpc(self, method, params=None, timeout=120):
        self.n += 1
        msg = {"jsonrpc": "2.0", "id": self.n, "method": method}
        if params is not None:
            msg["params"] = params
        self.p.stdin.write(json.dumps(msg) + "\n")
        self.p.stdin.flush()
        t0 = time.time()
        while True:
            line = self.p.stdout.readline()
            if not line:
                raise RuntimeError("the bridge closed the connection during " + method)
            r = json.loads(line)
            if r.get("id") == self.n:
                return r
            if time.time() - t0 > timeout:
                raise RuntimeError("timeout in " + method)

    def notify(self, method):
        self.p.stdin.write(json.dumps({"jsonrpc": "2.0", "method": method}) + "\n")
        self.p.stdin.flush()

    def tool(self, name, args=None):
        r = self.rpc("tools/call", {"name": name, "arguments": args or {}})
        assert "result" in r, r
        return r["result"]

    def text(self, name, args=None):
        res = self.tool(name, args)
        return res["isError"], "\n".join(c["text"] for c in res["content"] if c["type"] == "text")


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        global failed
        failed = True


failed = False
c = Client()
init = c.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "mcp_client.py", "version": "1"}})
check(init["result"]["serverInfo"]["name"] == "ou-editor" and init["result"]["protocolVersion"] == "2025-06-18", "initialize")
check("instructions" in init["result"], "the handshake carries the agent's instructions")
c.notify("notifications/initialized")
tools = c.rpc("tools/list")["result"]["tools"]
names = {t["name"] for t in tools}
check({"editor_describe_state", "editor_step", "editor_run_command", "editor_probe", "viewport_screenshot", "log_tail", "project_files", "editor_undo", "open_level", "list_levels", "play_start"} <= names, "tool list: %d tools" % len(names))
check(all("inputSchema" in t and t["description"] for t in tools), "every tool has a schema and a description")

err, txt = c.text("editor_describe_state")
st = json.loads(txt)
check(not err and st["project"]["open"] and st["unit"] == "l2_cliffclimb" and st["agent"]["mode"] == "auto", "editor_describe_state")

c.tool("agent_begin_turn") if False else None
err, txt = c.text("editor_step", {"step": {"do": "select-key", "key": "l2_cliffclimb/intro:3829"}})
check(not err, "select-key: " + txt[:80])
err, before = c.text("editor_probe", {"names": ["selection.local.x"]})
x0 = json.loads(before)["selection.local.x"]
err, txt = c.text("editor_step", {"step": {"do": "set-transform", "offset": [300, 0, 0]}})
check(not err and json.loads(txt)["history"]["changed"], "set-transform: " + txt[:100])
x1 = json.loads(c.text("editor_probe", {"names": ["selection.local.x"]})[1])["selection.local.x"]
check(abs((x1 - x0) - 300) < 0.1, "the rock moved 300 units (%.1f -> %.1f)" % (x0, x1))
res = c.tool("viewport_screenshot")
imgs = [x for x in res["content"] if x["type"] == "image"]
check(not res["isError"] and len(imgs) == 1 and imgs[0]["mimeType"] == "image/png", "viewport_screenshot returns an MCP image")
png = base64.b64decode(imgs[0]["data"])
check(png[:8] == b"\x89PNG\r\n\x1a\n" and len(png) > 2000, "the image is a real PNG (%d bytes)" % len(png))
open(os.path.join(out, "viewport.png"), "wb").write(png)
err, txt = c.text("editor_undo")
x2 = json.loads(c.text("editor_probe", {"names": ["selection.local.x"]})[1])["selection.local.x"]
check(not err and abs(x2 - x0) < 0.1, "editor_undo takes it back (%.1f)" % x2)
err, txt = c.text("editor_redo")
err, txt = c.text("editor_step", {"step": {"do": "key", "key": "Ctrl+S"}})
check(err, "raw key input is refused")
err, txt = c.text("editor_run_command", {"id": "agent.session-stop"})
check(err, "the agent cannot end its own session")
err, txt = c.text("project_files", {"action": "write", "path": "../outside.txt", "text": "x"})
check(err and not os.path.exists(os.path.join(os.getcwd(), "..", "outside.txt")), "project_files refuses a path outside the project")
err, txt = c.text("project_files", {"action": "write", "path": "notes/a.txt", "text": "from the client"})
err2, back = c.text("project_files", {"action": "read", "path": "notes/a.txt"})
check(not err and not err2 and back == "from the client", "project_files write and read")
err, txt = c.text("log_tail", {"lines": 5, "contains": "agent:"})
check(not err and "agent:" in txt, "log_tail shows the agent's own calls")
err, txt = c.text("list_levels")
check(not err and "l2_cliffclimb" in txt, "list_levels")
err, txt = c.text("editor_help")
check(not err and "set-transform" in txt and "Probes:" in txt, "editor_help carries the step vocabulary")
check(c.rpc("ping")["result"] == {}, "ping")
c.p.stdin.close()
check(c.p.wait(10) == 0, "the proxy exits when its client does")

bad = Client({"OU_AGENT_TOKEN": "0" * 64})
rc = bad.p.wait(15)
check(rc == 2, "a wrong token is refused (exit %s)" % rc)
print("FAILED" if failed else "OK")
sys.exit(1 if failed else 0)
