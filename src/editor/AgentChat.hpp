// The chat with an agent CLI (docs/agent.md "The Agent panel"): the transcript, the CLI child process, the user's message
// with its attachments, the turn bookkeeping (the bridge's turn = one undo entry), the per-project saved conversation.
// ImGui only for the thumbnails' textures; the panel (panels/AgentPanel.cpp) and the agent.* commands drive it.
#pragma once

#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>

#include <imgui.h>

#include "agent/Chat.hpp"
#include "agent/Harness.hpp"
#include "agent/Session.hpp"
#include "editor/Agent.hpp"

namespace ou::editor {

class AgentChat {
public:
    explicit AgentChat(AgentServices& services);
    ~AgentChat();
    AgentChat(const AgentChat&) = delete;
    AgentChat& operator=(const AgentChat&) = delete;

    agent::Chat transcript;

    enum class Status : uint8_t { Idle, Thinking, RunningTool, Waiting };
    Status status() const;
    static const char* statusName(Status s); // idle | thinking | running tool | waiting for you
    bool busy() const { return stage_ != Stage::Idle; }

    // ---- settings (preferences /agent/*; never a key: the CLI uses its own login) ----
    agent::Settings settings() const;
    void setSettings(const agent::Settings& s);
    bool autoAttach() const;
    void setAutoAttach(bool on);
    bool consented() const;
    static constexpr const char* kPanel = "AI Agent";

    // Which harnesses are installed / logged in (probed on a worker thread; the panel shows the result).
    void detect();                                                    // starts a probe unless one runs
    bool detecting() const { return detecting_; }
    std::map<std::string, agent::HarnessStatus> statuses() const;     // id -> last result
    agent::Settings settingsFor(const std::string& backend) const;    // the stored settings of that harness

    // ---- the user's actions ----
    // "" = taken (it may wait for the first-run consent or the screenshot); else why not.
    std::string send(const std::string& text, bool attachViewport);
    // Looks right / Undo that / Try again: canned follow-ups.
    std::string feedback(const std::string& kind);
    void stop();      // the user's Stop: calls cancelled, the CLI ended, "Stopped."
    void newChat();   // a fresh conversation (the CLI's too); the saved one is removed
    void clearView(); // empties the transcript but the CLI keeps its conversation
    void abort();     // the session ends: the CLI ends, no note
    void giveConsent();

    void tick(); // every drawn frame (AgentServices::pump)

    std::filesystem::path chatFile() const; // <project>/.oueditor/agent-chat.json ("" without a project)
    void saveChat();
    // A thumbnail of a tool's screenshot for the panel; empty ref when it cannot be decoded.
    ImTextureRef thumbnail(const agent::ChatImage& img, ImVec2& size);
    void dropTextures(); // before the ImGui context goes (EditorApp::shutdown)
    const std::vector<std::string>& stderrTail() const { return stderrTail_; }

private:
    enum class Stage : uint8_t { Idle, Consent, Capturing, Running };
    struct Pending {
        std::string text;
        bool attach = false;
    };
    void begin(const std::string& text, bool attach);
    void spawn(const std::string& text, std::vector<agent::ChatImage> images);
    void handle(const agent::Event& e);
    void endTurn();
    void fail(const std::string& why);
    void projectChanged();
    std::string contextBlock() const;
    bool generic() const { return settings().backend == "generic"; } // no tool cards in its output: the bridge's calls make them

    AgentServices& svc_;
    agent::SessionManager sess_;
    Stage stage_ = Stage::Idle;
    std::optional<Pending> pending_;
    std::string lastText_; // the message being worked on (the History label of the turn)
    AgentServices::Shot shot_;
    std::string attachDescription_;
    std::string projectDir_;
    bool turnDone_ = false;   // the CLI reported the end of the turn
    bool stopped_ = false;    // the user pressed Stop in this turn
    bool restored_ = false;
    std::vector<std::string> stderrTail_;
    struct Thumb {
        ImTextureData* tex = nullptr;
        ImVec2 size{};
        uint64_t used = 0;
    };
    std::unordered_map<size_t, Thumb> thumbs_;
    uint64_t frame_ = 0;
    std::thread prober_;
    std::atomic<bool> detecting_{false};
    mutable std::mutex statusMutex_;
    std::map<std::string, agent::HarnessStatus> status_;
};

void registerChatCommands(CommandRegistry& r); // Agent.cpp calls it from registerAgentCommands

} // namespace ou::editor
