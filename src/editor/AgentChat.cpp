// AgentChat (AgentChat.hpp; docs/agent.md "The Agent panel").
#include "editor/AgentChat.hpp"

#include "agent/Harness.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <imgui_internal.h>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "agent/Image.hpp"
#include "edit/Project.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {

using agent::ChatItem;
using agent::Event;
using Json = nlohmann::json;

namespace {
std::string keyName(const edit::Key& k) { return k.unit + "/" + k.local(); }
constexpr const char* kFeedback[][2] = {
    {"right", "That looks right, thank you. Nothing more to change: please stop here and say in one sentence what you changed."},
    {"undo", "Undo that: undo your last change (editor_undo), look at the viewport again and tell me what it shows now. Then wait for my next message."},
    {"again", "That is not what I wanted. Undo it and try again in a different way; look at the viewport before you tell me it is done."},
};

std::string describe(const Json& args) {
    std::string s = args.dump();
    return s.size() > 600 ? s.substr(0, 600) + " ..." : s;
}
} // namespace

AgentChat::AgentChat(AgentServices& s) : svc_(s) {
    svc_.onStop = [this] { sess_.stop(); };
    svc_.inlineAsks = [this] {
        const Panel* p = svc_.ctx.panel(kPanel);
        return p && p->visible;
    };
    svc_.onCallFinished = [this](const agent::CallRecord& r) {
        if (!generic() || stage_ != Stage::Running || r.status == agent::CallRecord::Status::Queued) return; // claude / mock events carry the cards
        ChatItem it;
        it.kind = ChatItem::Kind::Tool, it.tool = r.tool, it.args = r.describe, it.text = r.summary;
        it.state = r.status == agent::CallRecord::Status::Ok ? ChatItem::State::Ok : r.status == agent::CallRecord::Status::Denied ? ChatItem::State::Denied : ChatItem::State::Error;
        transcript.closeStreaming();
        transcript.add(std::move(it));
    };
}

AgentChat::~AgentChat() {
    if (prober_.joinable()) prober_.join(); // at most a few seconds: every probe has a deadline
}

void AgentChat::detect() {
    if (detecting_.exchange(true)) return;
    if (prober_.joinable()) prober_.join();
    std::vector<std::pair<const agent::Harness*, std::string>> jobs;
    for (const agent::Harness* h : agent::harnesses())
        if (!h->hidden) jobs.push_back({h, settingsFor(h->id).command});
    prober_ = std::thread([this, jobs] {
        for (const auto& [h, cmd] : jobs) {
            agent::HarnessStatus st = agent::detectHarness(*h, cmd);
            std::lock_guard lock(statusMutex_);
            status_[h->id] = std::move(st);
        }
        detecting_ = false;
    });
}

std::map<std::string, agent::HarnessStatus> AgentChat::statuses() const {
    std::lock_guard lock(statusMutex_);
    return status_;
}

// ---------------------------------------------------------------------------------------------------------- settings

// Command, extra arguments and model are remembered per harness (/agent/h/<id>/...): a model name of one CLI means nothing to another.
agent::Settings AgentChat::settings() const { return settingsFor(svc_.ctx.prefs.get<std::string>("/agent/backend", "claude")); }

agent::Settings AgentChat::settingsFor(const std::string& backend) const {
    const auto& p = svc_.ctx.prefs;
    agent::Settings s;
    s.backend = backend;
    const std::string k = "/agent/h/" + s.backend;
    const agent::Harness* h = agent::findHarness(s.backend);
    s.command = p.get<std::string>(k + "/command", "");
    if (s.command.empty() && h) s.command = h->command;
    s.args = agent::splitArgs(p.get<std::string>(k + "/args", ""));
    s.model = p.get<std::string>(k + "/model", "");
    s.passEnv = agent::splitArgs(p.get<std::string>("/agent/passEnv", ""));
    s.fullAccess = p.get("/agent/fullAccess", false);
    return s;
}

void AgentChat::setSettings(const agent::Settings& s) {
    auto& p = svc_.ctx.prefs;
    const std::string k = "/agent/h/" + s.backend;
    p.set("/agent/backend", s.backend), p.set(k + "/command", s.command), p.set(k + "/args", agent::joinArgs(s.args)), p.set(k + "/model", s.model);
    p.set("/agent/passEnv", agent::joinArgs(s.passEnv)), p.set("/agent/fullAccess", s.fullAccess);
}

bool AgentChat::autoAttach() const { return svc_.ctx.prefs.get("/agent/autoAttach", true); }
void AgentChat::setAutoAttach(bool on) { svc_.ctx.prefs.set("/agent/autoAttach", on); }
bool AgentChat::consented() const { return svc_.ctx.prefs.get("/agent/consent", false); }

void AgentChat::giveConsent() { svc_.ctx.prefs.set("/agent/consent", true); }

// ------------------------------------------------------------------------------------------------------------ status

AgentChat::Status AgentChat::status() const {
    if (svc_.asking()) return Status::Waiting;
    if (stage_ == Stage::Idle) return Status::Idle;
    if (stage_ == Stage::Consent) return Status::Waiting;
    for (auto it = transcript.items.rbegin(); it != transcript.items.rend() && it->kind != ChatItem::Kind::User; ++it)
        if (it->kind == ChatItem::Kind::Tool && it->state == ChatItem::State::Running) return Status::RunningTool;
    return Status::Thinking;
}

const char* AgentChat::statusName(Status s) {
    static const char* const n[] = {"idle", "thinking", "running tool", "waiting for you"};
    return n[int(s)];
}

// ------------------------------------------------------------------------------------------------------------ sending

std::string AgentChat::contextBlock() const {
    EditorContext& c = svc_.ctx;
    std::string s = "[Editor context]\nlevel: " + (c.host && c.host->world ? c.host->world->currentUnit().data.name : std::string("?")) +
                    " | mode: " + (c.mode == Mode::Edit ? "edit" : c.mode == Mode::Play ? "play" : "simulate") + "\n";
    const auto keys = c.selection.keys();
    if (keys.empty()) s += "selection: nothing\n";
    else {
        s += "selection (\"this one\"): ";
        for (size_t i = 0; i < keys.size() && i < 8; ++i) s += (i ? ", " : "") + keyName(keys[i]);
        if (keys.size() > 8) s += ", ... (" + std::to_string(keys.size()) + " in all)";
        s += "\n";
    }
    s += "A screenshot of the viewport is attached.";
    return s;
}

std::string AgentChat::send(const std::string& text, bool attach) {
    std::string t = text;
    while (!t.empty() && std::isspace(static_cast<unsigned char>(t.back()))) t.pop_back();
    if (t.empty()) return "type a message first";
    if (busy()) return "the agent is still working on the last message (Stop it first)";
    if (svc_.ctx.prompt) return "answer the open dialog first";
    if (!svc_.ctx.project) return "Open or create a project first: the agent changes the project's levels";
    if (!consented()) {
        pending_ = Pending{t, attach};
        stage_ = Stage::Consent;
        EditorContext::Prompt p;
        p.title = "AI Agent: what it can do";
        p.message =
            "The Agent panel starts an AI agent CLI on this computer (Claude Code, omp, pi, Codex or another one: your choice in the panel's Settings) and connects it to the editor.\n\n"
            "It can look at the viewport and the editor's state and change THIS project through the editor's own commands. Every change is undoable "
            "(one Ctrl+Z per message), and in Ask mode (the default) it asks before each change. It cannot write to the game folder or outside the project folder.\n\n"
            "Your messages, the viewport screenshots and selection you attach, and what the agent reads from the editor are sent to the provider that CLI is logged in to "
            "(for example Anthropic or OpenAI). The editor stores no keys or passwords: the CLI uses its own login.\n\n"
            "Stop it any time with the Stop button or Shift+Esc.";
        p.buttons = {"I understand, continue", "Cancel"};
        p.done = [this](EditorContext&, size_t button, const std::string&) {
            auto pend = std::move(pending_);
            pending_.reset();
            stage_ = Stage::Idle;
            if (button != 0 || !pend) return;
            giveConsent();
            begin(pend->text, pend->attach);
        };
        svc_.ctx.prompt = std::move(p);
        return "";
    }
    begin(t, attach);
    return "";
}

std::string AgentChat::feedback(const std::string& kind) {
    for (const auto& f : kFeedback)
        if (kind == f[0]) return send(f[1], autoAttach());
    return "feedback is right | undo | again";
}

void AgentChat::fail(const std::string& why) {
    transcript.add(ChatItem::Kind::Error, why);
    stage_ = Stage::Idle;
    svc_.endTurn();
}

void AgentChat::begin(const std::string& text, bool attach) {
    if (!svc_.active())
        if (const std::string why = svc_.startSession(); !why.empty()) {
            transcript.add(ChatItem::Kind::User, text);
            return fail("The agent session could not start: " + why);
        }
    lastText_ = text, turnDone_ = false, stopped_ = false, stderrTail_.clear();
    svc_.beginTurn(text);
    stage_ = Stage::Capturing;
    attachDescription_.clear();
    if (attach) {
        if (const std::string why = svc_.startShot(shot_, "Viewport", 1024); why.empty()) {
            const auto keys = svc_.ctx.selection.keys();
            attachDescription_ = "viewport screenshot" + std::string(keys.empty() ? "" : " + selection: " + keyName(keys[0]) + (keys.size() > 1 ? " (+" + std::to_string(keys.size() - 1) + ")" : ""));
            return; // spawn() follows when the screenshot is ready (tick)
        } else
            attachDescription_ = "(no screenshot: " + why + ")";
    }
    spawn(text, {});
}

void AgentChat::spawn(const std::string& text, std::vector<agent::ChatImage> images) {
    EditorContext& c = svc_.ctx;
    ChatItem user;
    user.kind = ChatItem::Kind::User, user.text = text, user.attachment = attachDescription_, user.images = images;
    transcript.add(std::move(user));
    agent::Turn t;
    t.text = text + (images.empty() ? "" : "\n\n" + contextBlock());
    t.images = std::move(images);
    t.resumeId = transcript.sessionId;
    t.mcpConfig = svc_.mcpConfigFile();
    t.socket = svc_.session().socketPath, t.token = svc_.session().token, t.proxy = AgentServices::selfExecutable();
    t.cwd = c.project ? c.project->dir() : std::filesystem::current_path();
    const std::string briefing = svc_.briefing();
    t.briefing = std::filesystem::path(t.socket).replace_extension(".briefing.md");
    t.briefingText = briefing;
    {
        std::ofstream f(t.briefing, std::ios::trunc);
        f << briefing;
        ::chmod(t.briefing.c_str(), 0600);
    }
    if (const std::string why = sess_.start(settings(), t); !why.empty()) return fail(why);
    stage_ = Stage::Running;
}

// ------------------------------------------------------------------------------------------------------------- events

void AgentChat::handle(const Event& e) {
    using K = Event::Kind;
    switch (e.kind) {
    case K::SessionId:
        if (!e.text.empty()) transcript.sessionId = e.text;
        break;
    case K::TextDelta:
        transcript.appendAgentText(e.text);
        break;
    case K::Text:
        transcript.finishAgentText(e.text);
        break;
    case K::ToolUse: {
        transcript.closeStreaming();
        ChatItem it;
        it.kind = ChatItem::Kind::Tool, it.id = e.id, it.tool = e.name, it.args = describe(e.input);
        transcript.add(std::move(it));
        break;
    }
    case K::ToolResult:
        if (ChatItem* it = transcript.tool(e.id)) {
            it->text = e.text, it->images = e.images;
            const bool denied = e.isError && e.text.find("the user denied") != std::string::npos;
            it->state = denied ? ChatItem::State::Denied : e.isError ? ChatItem::State::Error : ChatItem::State::Ok;
        }
        break;
    case K::TurnDone:
        turnDone_ = true;
        if (!e.id.empty()) transcript.sessionId = e.id;
        transcript.closeStreaming();
        if (e.isError && !stopped_) transcript.add(ChatItem::Kind::Error, e.text.empty() ? "The agent ended the turn with an error." : e.text);
        break;
    case K::Error:
        transcript.add(ChatItem::Kind::Error, e.text);
        break;
    case K::Stderr:
        stderrTail_.push_back(e.text);
        if (stderrTail_.size() > 8) stderrTail_.erase(stderrTail_.begin());
        break;
    case K::Exited: {
        transcript.closeStreaming();
        for (auto& it : transcript.items)
            if (it.kind == ChatItem::Kind::Tool && it.state == ChatItem::State::Running) it.state = ChatItem::State::Error, it.text = it.text.empty() ? "no result (the agent ended)" : it.text;
        if (e.stopped || stopped_) transcript.add(ChatItem::Kind::Note, "Stopped.");
        else if (e.code != 0 && !turnDone_) {
            std::string why = e.code == 127 ? "The agent command could not be started: " + settings().command + " (set it in the panel's Settings)."
                                            : "The agent command ended with status " + std::to_string(e.code) + " before it finished.";
            for (const auto& l : stderrTail_) why += "\n" + l;
            transcript.add(ChatItem::Kind::Error, why);
        } else if (!turnDone_ && generic()) { // a plain-text CLI: its output ended, the turn with it
        } else if (!turnDone_)
            transcript.add(ChatItem::Kind::Error, "The agent ended without an answer.");
        endTurn();
        break;
    }
    }
}

void AgentChat::endTurn() {
    stage_ = Stage::Idle;
    svc_.endTurn();
    saveChat();
}

void AgentChat::stop() {
    if (stage_ == Stage::Consent) {
        svc_.ctx.prompt.reset(), pending_.reset(), stage_ = Stage::Idle;
        return;
    }
    if (!busy()) return;
    stopped_ = true;
    svc_.stop(); // calls in flight end, the question closes, onStop ends the CLI
    if (stage_ == Stage::Capturing) { // not started yet: nothing to kill
        transcript.add(ChatItem::Kind::Note, "Stopped.");
        endTurn();
        return;
    }
    sess_.stop();
}

void AgentChat::abort() {
    if (stage_ == Stage::Consent) svc_.ctx.prompt.reset(), pending_.reset();
    if (busy()) stopped_ = true;
    sess_.stop();
    if (busy()) {
        std::vector<Event> evs;
        for (int i = 0; i < 40 && sess_.busy(); ++i) { // the CLI ends within its kill grace
            usleep(50'000);
        }
        sess_.poll(evs);
        stage_ = Stage::Idle;
    }
}

void AgentChat::newChat() {
    stop();
    transcript.clear();
    const auto f = chatFile();
    if (!f.empty()) {
        std::error_code ec;
        std::filesystem::remove(f, ec);
    }
}

void AgentChat::clearView() {
    transcript.items.clear();
    saveChat();
}

// ---------------------------------------------------------------------------------------------------------------- tick

void AgentChat::tick() {
    ++frame_;
    projectChanged();
    if (stage_ == Stage::Capturing) {
        AgentServices::ShotResult r;
        if (svc_.pollShot(shot_, r)) {
            std::vector<agent::ChatImage> images;
            if (r.error.empty()) images.push_back({"image/png", agent::base64(r.png)});
            else attachDescription_ = "(no screenshot: " + r.error + ")";
            spawn(lastText_, std::move(images));
        }
    }
    if (stage_ == Stage::Running || sess_.busy()) {
        std::vector<Event> evs;
        sess_.poll(evs);
        for (const Event& e : evs) handle(e);
    }
}

// ----------------------------------------------------------------------------------------------------- saved chat

std::filesystem::path AgentChat::chatFile() const {
    return svc_.ctx.project ? svc_.ctx.project->dir() / ".oueditor" / "agent-chat.json" : std::filesystem::path();
}

void AgentChat::saveChat() {
    const auto f = chatFile();
    if (f.empty() || transcript.items.empty()) return;
    try {
        std::filesystem::create_directories(f.parent_path());
        edit::writeAtomic(f, transcript.toJson().dump(1) + "\n"); // temp, read back, swap
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ou-editor: warning: the agent chat could not be saved: %s\n", e.what());
    }
}

void AgentChat::projectChanged() {
    const std::string dir = svc_.ctx.project ? svc_.ctx.project->dir().string() : std::string();
    if (dir == projectDir_ && restored_) return;
    if (!restored_ || dir != projectDir_) {
        if (busy()) {
            stopped_ = true;
            svc_.stop(); // the project the agent works on is gone
            sess_.stop();
        }
        if (!projectDir_.empty() && !transcript.items.empty()) { // the old project's chat, where it belongs
            try {
                const auto f = std::filesystem::path(projectDir_) / ".oueditor" / "agent-chat.json";
                std::filesystem::create_directories(f.parent_path());
                edit::writeAtomic(f, transcript.toJson().dump(1) + "\n");
            } catch (const std::exception&) {}
        }
        transcript.clear();
        projectDir_ = dir;
        restored_ = true;
        if (const auto f = chatFile(); !f.empty() && std::filesystem::exists(f)) {
            std::ifstream in(f);
            const Json j = Json::parse(in, nullptr, false);
            if (const std::string why = transcript.fromJson(j); !why.empty()) {
                std::fprintf(stderr, "ou-editor: warning: %s: %s (not restored)\n", f.c_str(), why.c_str());
                transcript.clear();
            }
        }
    }
}

// ------------------------------------------------------------------------------------------------------- thumbnails

ImTextureRef AgentChat::thumbnail(const agent::ChatImage& img, ImVec2& size) {
    const size_t key = std::hash<std::string>{}(img.base64) ^ img.base64.size();
    auto it = thumbs_.find(key);
    if (it == thumbs_.end()) {
        if (thumbs_.size() >= 32) { // drop the least recently drawn
            auto oldest = thumbs_.begin();
            for (auto i = thumbs_.begin(); i != thumbs_.end(); ++i)
                if (i->second.used < oldest->second.used) oldest = i;
            ImGui::UnregisterUserTexture(oldest->second.tex);
            IM_DELETE(oldest->second.tex);
            thumbs_.erase(oldest);
        }
        Thumb t;
        int w = 0, h = 0;
        std::vector<unsigned char> rgba;
        if (!agent::decodeThumbnail(img.base64, 360, w, h, rgba)) return {};
        t.tex = IM_NEW(ImTextureData)();
        t.tex->Create(ImTextureFormat_RGBA32, w, h);
        t.tex->UseColors = true;
        std::memcpy(t.tex->GetPixels(), rgba.data(), rgba.size());
        ImGui::RegisterUserTexture(t.tex);
        t.size = {float(w), float(h)};
        it = thumbs_.emplace(key, t).first;
    }
    it->second.used = frame_;
    size = it->second.size;
    ImTextureRef ref;
    ref._TexData = it->second.tex;
    return ref;
}

void AgentChat::dropTextures() {
    for (auto& [k, t] : thumbs_) {
        ImGui::UnregisterUserTexture(t.tex);
        IM_DELETE(t.tex);
    }
    thumbs_.clear();
}

// ----------------------------------------------------------------------------------------------------------- commands

void registerChatCommands(CommandRegistry& r) {
    auto chat = [](EditorContext& c) -> AgentChat* { return c.agent ? c.agent->chat.get() : nullptr; };
    r.add({.id = "agent.open-panel", .label = "Open AI Agent Panel", .category = "Agent", .tooltip = "Shows the AI Agent panel: chat with an agent that changes the level through the editor's own commands.",
           .run = [](EditorContext& c) {
               if (Panel* p = c.panel(AgentChat::kPanel)) p->visible = true, ImGui::SetWindowFocus(AgentChat::kPanel);
           }});
    r.add({.id = "agent.new-chat", .label = "New Agent Chat", .category = "Agent", .tooltip = "Stops the agent and starts a fresh conversation (the saved chat of this project is removed).",
           .run = [chat](EditorContext& c) { chat(c)->newChat(); }});
    r.add({.id = "agent.clear-chat", .label = "Clear Agent Chat View", .category = "Agent", .tooltip = "Empties the transcript; the agent keeps its conversation.",
           .run = [chat](EditorContext& c) { chat(c)->clearView(); }});
    r.add({.id = "agent.attach-screenshot", .label = "Attach Viewport to Agent Messages", .category = "Agent",
           .tooltip = "Sends the current viewport screenshot and selection with each message, so \"this one\" and \"too dark\" mean what you see.",
           .run = [chat](EditorContext& c) { chat(c)->setAutoAttach(!chat(c)->autoAttach()); },
           .checked = [chat](EditorContext& c) { return chat(c) && chat(c)->autoAttach(); }});
}

} // namespace ou::editor
