// AgentServices: the agent bridge bound to the editor (Agent.hpp; docs/agent.md): the session, the turn's single History
// entry, the permission question as the editor's modal prompt, and the agent.* commands.
#include "editor/Agent.hpp"

#include <cstdio>
#include <algorithm>
#include <fcntl.h>

#include <SDL3/SDL_clipboard.h>
#include <sys/stat.h>
#include <unistd.h>

#include "editor/AgentChat.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {

using agent::Answer;

AgentServices::AgentServices(EditorContext& c, EditorTest::Host& h) : ctx(c), host(h) {
    bridge.version = "0.3";
    bridge.hooks.ask = [this](const agent::AskRequest& r, std::function<void(Answer)> a) { ask(r, std::move(a)); };
    bridge.hooks.cancelAsk = [this] { cancelAsk(); };
    bridge.hooks.beforeRun = [this](const agent::Call&, agent::Class) { beforeMutation(); };
    bridge.hooks.afterRun = [this](const agent::Call&, agent::Class) { afterMutation(); };
    bridge.hooks.stopped = [this] {
        if (onStop) onStop();
    };
    bridge.hooks.finished = [this](const agent::CallRecord& r) { // the Log panel keeps the story of what the agent did
        static const char* const names[] = {"queued", "asking", "running", "ok", "error", "denied", "cancelled"};
        std::fprintf(stderr, "ou-editor: agent: %s %s [%s] %s\n", r.tool.c_str(), r.describe.c_str(), names[int(r.status)], r.summary.c_str());
        if (onCallFinished) onCallFinished(r);
    };
    bridge.instructions =
        "You are connected to the OpenUnderworld level editor (Tomb Raider: Underworld). The user watches the viewport and "
        "chats with you. Look first (editor_describe_state, viewport_screenshot), change things with editor_step (the editor's "
        "own test-step vocabulary: editor_help lists it) and editor_run_command, then LOOK AGAIN with viewport_screenshot to "
        "check the result before you tell the user it is done. Every change you make in one turn is one undo entry. "
        "Game files are read-only; project_files only touches the open project folder. If a call is refused or denied, do not "
        "work around it: tell the user.";
    registerAgentTools(*this);
    bridge.resources.push_back({"ou-editor://reference", "Editor agent reference", "The step and probe vocabulary of editor_step / editor_probe, the permission rules and what the agent cannot do (also docs/agent-reference.md).",
                                "text/markdown", [] { return agentReference(); }});
    chat = std::make_unique<AgentChat>(*this);
}

AgentServices::~AgentServices() { stopSession(); }

std::string AgentServices::selfExecutable() {
    char buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof buf - 1);
    return n > 0 ? std::string(buf, size_t(n)) : std::string("ou-editor");
}

void AgentServices::setMode(agent::Mode m) {
    bridge.setMode(m);
    ctx.prefs.set("/agent/mode", agent::modeName(m));
}

std::string AgentServices::startSession() {
    if (bridge.running()) return "an agent session is already running";
    agent::Mode mode = agent::Mode::Ask; // the default: ask before every change
    agent::parseMode(ctx.prefs.get<std::string>("/agent/mode", "ask"), mode);
    bridge.setMode(mode);
    bridge.limits.maxCallsPerTurn = std::max(1, ctx.prefs.get("/agent/maxCallsPerTurn", 200));
    bridge.limits.maxMutationsPerTurn = std::max(1, ctx.prefs.get("/agent/maxMutationsPerTurn", 100));
    bridge.limits.maxCallsPerMinute = std::max(1, ctx.prefs.get("/agent/maxCallsPerMinute", 240));
    if (const std::string why = bridge.start(session_); !why.empty()) return why;
    configFile_ = std::filesystem::path(session_.socketPath).replace_extension(".mcp.json");
    {
        const int fd = ::open(configFile_.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0) {
            bridge.stop();
            return "cannot write " + configFile_.string();
        }
        const std::string text = mcpConfig().dump(2) + "\n";
        const bool ok = ::write(fd, text.data(), text.size()) == ssize_t(text.size());
        ::close(fd);
        if (!ok) {
            bridge.stop();
            return "cannot write " + configFile_.string();
        }
    }
    turnStart_.reset();
    groupEnd_ = ctx.history.position();
    std::fprintf(stderr, "ou-editor: agent session started (mode %s): MCP config %s\n", agent::modeName(bridge.mode()), configFile_.c_str());
    return "";
}

void AgentServices::stopSession() {
    if (chat) chat->abort(); // the agent CLI lives only as long as its session
    if (!bridge.running()) return;
    bridge.stop();
    cancelAsk();
    std::error_code ec;
    std::filesystem::remove(configFile_, ec);
    std::filesystem::remove_all(configFile_.string() + ".d", ec); // the harnesses' per-run scratch folder
    configFile_.clear();
    session_ = {};
    std::fprintf(stderr, "ou-editor: agent session ended\n");
}

nlohmann::json AgentServices::mcpConfig() const {
    return {{"mcpServers",
             {{"ou-editor",
               {{"command", selfExecutable()},
                {"args", nlohmann::json::array({"--agent-bridge-stdio"})},
                {"env", {{"OU_AGENT_SOCKET", session_.socketPath}, {"OU_AGENT_TOKEN", session_.token}}}}}}}};
}

void AgentServices::beginTurn(const std::string& msg) {
    bridge.beginTurn(msg);
    turnStart_.reset(); // the turn's first change makes its entry
}

void AgentServices::endTurn() {
    bridge.endTurn();
    turnStart_.reset();
}

void AgentServices::stop() { bridge.cancel("stopped by the user"); }

void AgentServices::userStop() {
    if (chat && chat->busy()) chat->stop();
    else stop();
}

void AgentServices::beforeMutation() {
    auto& h = ctx.history;
    if (h.position() != groupEnd_) turnStart_.reset(); // the user edited (or undid) in between: the next change starts a new entry
    callStart_ = h.position();
    mutating_ = true;
}

void AgentServices::afterMutation() {
    settleHistory();
    mutating_ = false;
}

void AgentServices::settleHistory() {
    if (!mutating_) return;
    auto& h = ctx.history;
    if (h.position() > callStart_) {
        if (!turnStart_) turnStart_ = callStart_, ++turnEntries_;
        h.collapse(*turnStart_, bridge.turnLabel());
    } else if (h.position() < callStart_) {
        turnStart_.reset(); // undo / redo or a closed project
    }
    groupEnd_ = h.position();
}

// ---- the permission question: the editor's modal prompt ----

void AgentServices::ask(const agent::AskRequest& r, std::function<void(Answer)> answer) {
    pendingAsk_ = PendingAsk{r, std::move(answer), false};
    showAsk();
}

void AgentServices::showAsk() {
    if (!pendingAsk_ || pendingAsk_->shown || ctx.prompt) return;
    if (inlineAsks && inlineAsks()) return; // the Agent panel asks, in the chat // another question is open: this one waits
    const agent::AskRequest& r = pendingAsk_->request;
    EditorContext::Prompt p;
    const bool destructive = r.cls == agent::Class::Destructive;
    p.title = destructive ? "Agent: allow this irreversible action?" : "Agent: allow this change?";
    p.message = r.turnLabel + "\n\nThe agent wants to run:\n    " + r.tool + "  " + r.describe + "\n\n" +
                (destructive ? "This cannot be undone with Ctrl+Z (saving, closing or opening a project, overwriting a file)."
                             : "It is applied now and joins this turn's single undo entry.");
    p.buttons = {"Allow once", destructive ? "Allow this for the chat" : "Allow changes for the chat", "Deny"};
    p.done = [this](EditorContext&, size_t button, const std::string&) {
        if (!pendingAsk_) return;
        auto answer = std::move(pendingAsk_->answer);
        pendingAsk_.reset();
        if (answer) answer(button == 0 ? Answer::AllowOnce : button == 1 ? Answer::AllowChat : Answer::Deny);
    };
    ctx.prompt = std::move(p);
    pendingAsk_->shown = true;
}

std::string agentReference() {
    std::string s =
        "# Agent reference\n\n"
        "What an agent connected to the OpenUnderworld editor (tools `editor_step`, `editor_probe`, `editor_run_command`, ...) can do. "
        "Generated by `ou-editor --agent-reference`; the vocabulary below is the editor's own scripted-test format (`src/editor/EditorTest.hpp`), "
        "so it cannot go stale.\n\n"
        "## Rules\n\n"
        "1. Look first: `editor_describe_state`, then `viewport_screenshot`. After every change take a screenshot and check it before you say it worked.\n"
        "2. Keep edits small, one thing at a time. Say in plain words what you changed. Everything you change in one turn is ONE undo entry.\n"
        "3. \"This one\" is the selection sent with the user's message; \"too dark\" refers to the attached viewport screenshot.\n"
        "4. Ask the user when unsure. If a call is refused or denied, do not work around it: tell the user.\n"
        "5. The game folder is read-only. `project_files` only touches the open project folder (never `project.json`, `levels/`, `.git`, secrets).\n\n"
        "## Permission classes\n\n"
        "* Read: probes, screenshots, the log, project file reads. Always allowed.\n"
        "* View: camera, selection, panels, Play / Pause / Stop: allowed even in Read only mode.\n"
        "* Mutate: anything that changes the project. Asks in Ask mode, free in Auto mode.\n"
        "* Destructive: saving, closing / opening / creating a project, reverting, deleting, importing a level, overwriting a project file. Always asks.\n"
        "* Not available: raw `key` / `mouse`, the `command` and `screenshot` steps (use `editor_run_command`, `viewport_screenshot`), `prompt`, `quit-event`, `crash`, `content-write` (use `project_files`), the `agent-*` steps.\n\n"
        "## Vocabulary\n\n"
        "Used as `editor_step {\"step\": {\"do\": ...}}` and `editor_probe {\"names\": [...]}`; paths in steps are relative to the project folder. "
        "`expect` steps are not needed: read probes instead.\n\n```\n";
    s += kStepVocabulary;
    s += "\n```\n";
    return s;
}

std::string AgentServices::briefing() const {
    std::string s =
        "# You are inside the OpenUnderworld level editor\n\n"
        "The user is editing a Tomb Raider: Underworld level in a 3D editor and chats with you in its Agent panel. They watch the viewport. "
        "You change the project through the editor's own tools, and the user sees every change live.\n\n"
        "## How to work\n\n"
        "1. Look first: `editor_describe_state`, then `viewport_screenshot`. After EVERY change take a screenshot and check it before you say it worked.\n"
        "2. Keep edits small, one thing at a time. After a change say in one or two plain sentences what you changed.\n"
        "3. A user message may start with an 'Editor context' block: the selection and camera, and a viewport screenshot. \"This one\" is the selection; \"too dark\" is about the screenshot.\n"
        "4. Ask the user when unsure. If a call is refused, denied or stopped, do not work around it: tell the user.\n"
        "5. Never touch the game folder (read-only). `project_files` only reaches the open project folder.\n"
        "6. Everything you change in one turn is ONE undo entry; the user can undo it with one click.\n"
        "7. Vocabulary of `editor_step` / `editor_probe`: call `editor_help` or read the resource `ou-editor://reference`.\n\n"
        "## Tools\n\n";
    for (const auto& t : bridge.tools()) s += "* `" + t.name + "`: " + t.description.substr(0, t.description.find(". ") == std::string::npos ? 160 : t.description.find(". ") + 1) + "\n";
    return s;
}

void AgentServices::answerAsk(Answer a) {
    if (!pendingAsk_) return;
    if (pendingAsk_->shown) ctx.prompt.reset(); // answered in the panel while the modal was up
    auto answer = std::move(pendingAsk_->answer);
    pendingAsk_.reset();
    if (answer) answer(a);
}

void AgentServices::cancelAsk() {
    if (pendingAsk_ && pendingAsk_->shown) ctx.prompt.reset();
    pendingAsk_.reset();
}

void AgentServices::pump() {
    chat->tick();
    showAsk();
    bridge.pump();
    showAsk(); // a call that needs the user's answer asked just now
}

// ---- commands ----

void registerAgentCommands(CommandRegistry& r) {
    auto services = [](EditorContext& c) -> AgentServices* { return c.agent; };
    auto needSession = [services](EditorContext& c) -> std::string {
        const AgentServices* a = services(c);
        return a && a->active() ? "" : "Start an agent session first (Agent > Start Session).";
    };
    r.add({.id = "agent.session-start", .label = "Start Agent Session", .category = "Agent",
           .tooltip = "Opens the local agent bridge: a private socket and token that an agent CLI (Claude Code, omp, codex) reaches over MCP. Off until you start it. The MCP config file is written next to the socket and its path is in the Log.",
           .disabled = [services](EditorContext& c) -> std::string { return services(c) && services(c)->active() ? "A session is already running." : ""; },
           .run = [services](EditorContext& c) {
               if (const std::string why = services(c)->startSession(); !why.empty()) c.notify.error("Agent session: " + why);
               else c.notify.info("Agent session started: " + services(c)->mcpConfigFile().string());
           }});
    r.add({.id = "agent.session-stop", .label = "End Agent Session", .category = "Agent", .tooltip = "Closes the agent bridge: its socket and token are gone, calls in flight end.",
           .disabled = needSession, .run = [services](EditorContext& c) { services(c)->stopSession(), c.notify.info("Agent session ended."); }});
    r.add({.id = "agent.stop", .label = "Stop Agent", .category = "Agent", .shortcut = ImGuiKey_Escape | ImGuiMod_Shift,
           .tooltip = "Cancels the agent's calls in flight and the rest of its turn. What it already changed stays (one Ctrl+Z undoes the turn).",
           .disabled = needSession, .run = [services](EditorContext& c) { services(c)->userStop(), c.notify.warn("Agent stopped."); }});
    r.add({.id = "agent.pause", .label = "Pause Agent", .category = "Agent",
           .tooltip = "Holds the agent's next tool call until you resume; the call in flight finishes.",
           .disabled = needSession,
           .run = [services](EditorContext& c) { services(c)->setPaused(!services(c)->bridge.paused()); },
           .checked = [services](EditorContext& c) { return services(c) && services(c)->bridge.paused(); }});
    struct M { const char* id; const char* label; agent::Mode mode; const char* tip; };
    for (const M& m : {M{"agent.mode-read-only", "Agent: Read Only", agent::Mode::ReadOnly, "The agent may look (probes, screenshots, the log, files) and move the camera / selection; any change is refused."},
                       M{"agent.mode-ask", "Agent: Ask Before Changes", agent::Mode::Ask, "A prompt before each change (Allow once / Allow for this chat / Deny). The default."},
                       M{"agent.mode-auto", "Agent: Auto", agent::Mode::Auto, "Changes are applied without asking; saving, closing or opening a project, deleting and overwriting files still ask."}})
        r.add({.id = m.id, .label = m.label, .category = "Agent", .tooltip = m.tip,
               .run = [services, mode = m.mode](EditorContext& c) {
                   if (services(c)) services(c)->setMode(mode);
               },
               .checked = [services, mode = m.mode](EditorContext& c) { return services(c) && services(c)->bridge.mode() == mode; }});
    r.add({.id = "agent.copy-mcp-config", .label = "Copy Agent MCP Config Path", .category = "Agent",
           .tooltip = "Copies the path of the session's MCP config file (mode 0600; it holds the session token) to the clipboard: `claude --mcp-config <path>`.",
           .disabled = needSession, .run = [services](EditorContext& c) { SDL_SetClipboardText(services(c)->mcpConfigFile().c_str()); }});
    registerChatCommands(r);
}

} // namespace ou::editor
