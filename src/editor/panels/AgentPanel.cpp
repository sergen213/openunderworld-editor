// AI Agent: the chat with an agent CLI that changes the level through the editor's own commands (docs/agent.md). The
// transcript (you, the agent's streamed words, tool-call cards with their screenshots, the permission question), the
// input (Enter sends, Shift+Enter is a new line), Attach viewport, quick feedback, the status line and the settings.
#include <algorithm>
#include <cstring>

#include <imgui.h>

#include "editor/AgentChat.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {
namespace {

using agent::ChatItem;

const ImVec4 kGreen{0.45f, 0.85f, 0.5f, 1}, kRed{0.95f, 0.45f, 0.4f, 1}, kAmber{0.95f, 0.75f, 0.3f, 1}, kBlue{0.5f, 0.75f, 1.0f, 1}, kDim{0.62f, 0.62f, 0.66f, 1};

void wrapped(const std::string& text, const ImVec4* colour = nullptr) {
    ImGui::PushTextWrapPos(0);
    if (colour) ImGui::PushStyleColor(ImGuiCol_Text, *colour);
    ImGui::TextUnformatted(text.c_str(), text.c_str() + text.size());
    if (colour) ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

class AgentPanel final : public Panel {
public:
    AgentPanel() : Panel(AgentChat::kPanel, Slot::Right) {}

    void draw(EditorContext& ctx) override {
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        AgentServices* a = ctx.agent;
        if (!a) {
            ImGui::TextDisabled("The agent is not available in this run.");
            return ImGui::End();
        }
        AgentChat& chat = *a->chat;
        header(ctx, *a, chat);
        const float inputH = ImGui::GetTextLineHeightWithSpacing() * 2.5f + ImGui::GetFrameHeightWithSpacing() * 2 + 12;
        if (ImGui::BeginChild("##transcript", {0, -inputH}, ImGuiChildFlags_Borders)) transcript(ctx, *a, chat);
        ImGui::EndChild();
        input(ctx, *a, chat);
        ImGui::End();
    }

private:
    static ImVec4 statusColour(AgentChat::Status s) { return s == AgentChat::Status::Idle ? kGreen : s == AgentChat::Status::Waiting ? kAmber : kBlue; }

    void header(EditorContext& ctx, AgentServices& a, AgentChat& chat) {
        const auto st = chat.status();
        ImGui::TextColored(statusColour(st), "\xE2\x97\x8F"); // a filled circle
        ImGui::SameLine();
        ImGui::TextUnformatted(AgentChat::statusName(st));
        if (a.bridge.paused()) ImGui::SameLine(), ImGui::TextColored(kAmber, "| paused");
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 150);
        ImGui::BeginDisabled(!chat.busy());
        if (ImGui::Button("Stop")) chat.stop();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Cancels the agent's work now (Shift+Esc). What it already changed stays: one Ctrl+Z undoes the turn.");
        ImGui::SameLine();
        if (ImGui::Button("New chat")) chat.newChat();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("A fresh conversation. The saved chat of this project is removed.");
        // Mode: what the agent may do without asking.
        static const char* const modes[] = {"Read only", "Ask before changes", "Auto (destructive still asks)"};
        int m = a.bridge.mode() == agent::Mode::ReadOnly ? 0 : a.bridge.mode() == agent::Mode::Ask ? 1 : 2;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 70);
        if (ImGui::Combo("##mode", &m, modes, 3)) a.setMode(m == 0 ? agent::Mode::ReadOnly : m == 1 ? agent::Mode::Ask : agent::Mode::Auto);
        ImGui::SameLine();
        if (ImGui::Button(a.bridge.paused() ? "Resume" : "Pause")) a.setPaused(!a.bridge.paused());
        if (ImGui::CollapsingHeader("Settings")) settings(ctx, a, chat);
    }

    void settings(EditorContext& ctx, AgentServices& a, AgentChat& chat) {
        agent::Settings s = chat.settings();
        bool changed = false;
        if (loadedBackend_ != s.backend) { // the fields belong to the chosen harness
            std::snprintf(command_, sizeof command_, "%s", s.command.c_str());
            std::snprintf(args_, sizeof args_, "%s", agent::joinArgs(s.args).c_str());
            std::snprintf(env_, sizeof env_, "%s", agent::joinArgs(s.passEnv).c_str());
            std::snprintf(model_, sizeof model_, "%s", s.model.c_str());
            loadedBackend_ = s.backend;
        }
        if (!probed_) probed_ = true, chat.detect();
        const agent::Harness* cur = agent::findHarness(s.backend);
        const auto status = chat.statuses();
        if (s.backend == "mock") ImGui::TextDisabled("harness: mock (tests)");
        else if (ImGui::BeginCombo("Agent", cur ? cur->label : s.backend.c_str())) {
            for (const agent::Harness* h : agent::harnesses()) {
                if (h->hidden) continue;
                const auto it = status.find(h->id);
                const char* mark = it == status.end() ? "" : it->second.state == agent::HarnessStatus::State::NotFound ? "   (not found)"
                                   : it->second.state == agent::HarnessStatus::State::NotLoggedIn ? "   (not logged in)" : "";
                if (ImGui::Selectable((std::string(h->label) + mark).c_str(), s.backend == h->id) && s.backend != h->id) {
                    s = chat.settingsFor(h->id);
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        if (const auto it = status.find(s.backend); it != status.end() && s.backend != "mock") {
            using St = agent::HarnessStatus::State;
            const ImVec4 col = it->second.state == St::LoggedIn ? ImVec4(0.45f, 0.85f, 0.5f, 1) : it->second.state == St::Unknown ? ImVec4(0.75f, 0.75f, 0.75f, 1)
                               : it->second.state == St::NotLoggedIn ? ImVec4(0.95f, 0.8f, 0.35f, 1) : ImVec4(0.95f, 0.45f, 0.4f, 1);
            ImGui::TextColored(col, "%s", it->second.detail.c_str());
            if (!it->second.path.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", it->second.path.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton(chat.detecting() ? "checking..." : "Check again") && !chat.detecting()) chat.detect();
        } else if (chat.detecting()) ImGui::TextDisabled("checking which agents are installed...");
        if (cur && *cur->setup && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", cur->setup);
        if (changed) { // a new harness: its own command / arguments / model are loaded next frame
            chat.setSettings(s);
            return;
        }
        const bool generic = s.backend == "generic";
        if (ImGui::InputTextWithHint("Command", cur && *cur->command ? cur->command : "path of the CLI", command_, sizeof command_)) s.command = command_, changed = true;
        if (ImGui::InputText(generic ? "Arguments" : "Extra arguments", args_, sizeof args_)) s.args = agent::splitArgs(args_), changed = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(generic ? "Placeholders: {prompt} (else the message goes to stdin), {mcp_config}, {briefing}, {socket}, {token}, {proxy}, {cwd}.\nThe CLI must reach the editor's MCP server itself (docs/agent.md).\nIt uses its own login."
                                      : "Added to the CLI's command line (before the message).");
        if (!generic && ImGui::InputTextWithHint("Model", "the CLI's own default", model_, sizeof model_)) s.model = model_, changed = true;
        if (ImGui::IsItemHovered() && !generic) ImGui::SetTooltip("Passed as the CLI's --model / -m. Empty = whatever the CLI would use by itself.");
        if (ImGui::InputText("Pass-through env names", env_, sizeof env_)) s.passEnv = agent::splitArgs(env_), changed = true;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Names of environment variables handed on to the CLI (e.g. OPENAI_API_KEY for a CLI configured with an API key).\nOnly the names are stored, never values; the CLIs normally use their own login.");
        if (!generic) {
            bool full = s.fullAccess;
            if (ImGui::Checkbox("Full access (files + shell)", &full)) {
                if (!full) s.fullAccess = false, changed = true;
                else if (!ctx.prompt) {
                    EditorContext::Prompt p;
                    p.title = "Agent: allow full access?";
                    p.message = "With full access the agent CLI may also read and write files and run shell commands on this computer, with your user's rights, in the project folder and beyond. "
                                "The editor's own permission modes do NOT cover those tools.\n\nOnly enable this for work you trust.";
                    p.buttons = {"Enable full access", "Cancel"};
                    p.done = [this](EditorContext& c, size_t button, const std::string&) {
                        if (button != 0 || !c.agent) return;
                        agent::Settings n = c.agent->chat->settings();
                        n.fullAccess = true;
                        c.agent->chat->setSettings(n);
                    };
                    ctx.prompt = std::move(p);
                }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Off: only the editor's tools (Codex still has its read-only shell).\nOn: the CLI's own file and shell tools too (asks first, with a warning).");
        }
        bool attach = chat.autoAttach();
        if (ImGui::Checkbox("Attach the viewport to every message", &attach)) chat.setAutoAttach(attach);
        int steps = ctx.prefs.get("/agent/maxCallsPerTurn", 200);
        ImGui::SetNextItemWidth(120);
        if (ImGui::InputInt("Max steps per turn", &steps, 10, 50)) {
            steps = std::clamp(steps, 1, 2000);
            ctx.prefs.set("/agent/maxCallsPerTurn", steps), a.bridge.limits.maxCallsPerTurn = steps;
        }
        if (changed) chat.setSettings(s);
        ImGui::TextDisabled("Data goes to the provider your CLI is logged in to. No keys are stored here.");
    }

    void card(EditorContext&, AgentChat& chat, ChatItem& it) {
        const ImVec4 col = it.state == ChatItem::State::Ok ? kGreen : it.state == ChatItem::State::Running ? kAmber : it.state == ChatItem::State::Denied ? kAmber : kRed;
        const char* tag = it.state == ChatItem::State::Ok ? "ok" : it.state == ChatItem::State::Running ? "running" : it.state == ChatItem::State::Denied ? "denied" : "error";
        std::string brief = it.args.size() > 90 ? it.args.substr(0, 90) + "..." : it.args;
        const bool open = ImGui::TreeNodeEx("##card", ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding, "%s", it.tool.c_str());
        ImGui::SameLine();
        ImGui::TextColored(col, "[%s]", tag);
        ImGui::SameLine();
        ImGui::TextDisabled("%s", brief.c_str());
        if (open) {
            ImGui::TextDisabled("arguments");
            wrapped(it.args, &kDim);
            if (!it.text.empty()) {
                ImGui::TextDisabled("result");
                wrapped(it.text.size() > 3000 ? it.text.substr(0, 3000) + " ..." : it.text);
            }
            ImGui::TreePop();
        }
        for (const agent::ChatImage& img : it.images) {
            ImVec2 sz;
            const ImTextureRef tex = chat.thumbnail(img, sz);
            if (!tex._TexData && !tex._TexID) continue;
            const float w = std::min(sz.x, std::max(120.0f, ImGui::GetContentRegionAvail().x - 8));
            ImGui::Image(tex, {w, w * sz.y / sz.x});
        }
    }

    void transcript(EditorContext& ctx, AgentServices& a, AgentChat& chat) {
        auto& items = chat.transcript.items;
        if (items.empty()) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextDisabled("Ask the agent to look at the level or change it, e.g. \"make this room darker\". Select an object and say \"move this one up\".");
            ImGui::TextDisabled("Every change one message makes is one undo entry.");
            ImGui::PopTextWrapPos();
        }
        const bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 6;
        for (ChatItem& it : items) {
            ImGui::PushID(int(it.serial));
            switch (it.kind) {
            case ChatItem::Kind::User:
                ImGui::TextColored(kBlue, "You");
                wrapped(it.text);
                if (!it.attachment.empty()) ImGui::TextDisabled("sent with: %s", it.attachment.c_str());
                for (const agent::ChatImage& img : it.images) {
                    ImVec2 sz;
                    const ImTextureRef tex = chat.thumbnail(img, sz);
                    if (!tex._TexData && !tex._TexID) continue;
                    const float w = std::min(160.0f, sz.x);
                    ImGui::Image(tex, {w, w * sz.y / sz.x});
                }
                break;
            case ChatItem::Kind::Agent:
                ImGui::TextColored(kGreen, "Agent");
                wrapped(it.text);
                break;
            case ChatItem::Kind::Tool:
                card(ctx, chat, it);
                break;
            case ChatItem::Kind::Note:
                wrapped(it.text, &kDim);
                break;
            case ChatItem::Kind::Error:
                wrapped(it.text, &kRed);
                break;
            }
            ImGui::PopID();
            ImGui::Spacing();
        }
        if (const agent::AskRequest* r = a.asking()) { // the permission question, inline
            ImGui::Separator();
            const bool destructive = r->cls == agent::Class::Destructive;
            ImGui::TextColored(kAmber, destructive ? "Allow this irreversible action?" : "Allow this change?");
            wrapped(r->tool + "  " + r->describe);
            if (destructive) wrapped("This cannot be undone with Ctrl+Z.", &kDim);
            if (ImGui::Button("Allow once")) a.answerAsk(agent::Answer::AllowOnce);
            ImGui::SameLine();
            if (ImGui::Button(destructive ? "Allow this for the chat" : "Allow changes for the chat")) a.answerAsk(agent::Answer::AllowChat);
            ImGui::SameLine();
            if (ImGui::Button("Deny")) a.answerAsk(agent::Answer::Deny);
            ImGui::Separator();
        }
        const size_t sig = items.size() * 1000003u + (items.empty() ? 0 : items.back().text.size()) + (a.asking() ? 7 : 0);
        if (sig != lastSig_ && (atBottom || lastSig_ == 0)) ImGui::SetScrollHereY(1.0f);
        lastSig_ = sig;
    }

    void input(EditorContext& ctx, AgentServices&, AgentChat& chat) {
        const auto& items = chat.transcript.items;
        if (!chat.busy() && !items.empty() && items.back().kind != ChatItem::Kind::User) { // quick feedback after an answer
            if (ImGui::SmallButton("Looks right")) chat.feedback("right");
            ImGui::SameLine();
            if (ImGui::SmallButton("Undo that")) chat.feedback("undo");
            ImGui::SameLine();
            if (ImGui::SmallButton("Try again")) chat.feedback("again");
        }
        bool attach = chat.autoAttach();
        if (ImGui::Checkbox("Attach viewport", &attach)) chat.setAutoAttach(attach);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Sends the current viewport screenshot and your selection with the message: \"this one\", \"too dark\".");
        const bool disabled = chat.busy();
        ImGui::BeginDisabled(disabled);
        bool send = ImGui::InputTextMultiline("##input", input_, sizeof input_, {-70, ImGui::GetTextLineHeightWithSpacing() * 2.5f},
                                              ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine);
        ImGui::SameLine();
        send |= ImGui::Button("Send", {-FLT_MIN, ImGui::GetTextLineHeightWithSpacing() * 2.5f});
        ImGui::EndDisabled();
        if (send && !disabled) {
            const std::string why = chat.send(input_, attach);
            if (why.empty()) input_[0] = 0, ImGui::SetKeyboardFocusHere(-2);
            else ctx.notify.warn(why);
        }
    }

    char input_[8192] = "";
    char command_[512] = "", args_[1024] = "", env_[512] = "", model_[128] = "";
    std::string loadedBackend_;
    bool probed_ = false;
    size_t lastSig_ = 0;
};

} // namespace

OU_EDITOR_PANEL(AgentPanel, 3300);

} // namespace ou::editor
