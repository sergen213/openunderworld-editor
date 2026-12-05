// The editor application (docs/ARCHITECTURE.md §5): app::EditorHooks on ou-game's own host loop. Dear ImGui (docking)
// draws through the engine renderer's native UI pass (FrameOptions::nativeUi: ImGui_ImplVulkan with dynamic rendering
// or ImGui_ImplOpenGL3), on the engine's SDL3 window; the 3D scene renders into the Viewport panel
// (FrameOptions::sceneRect). The services and session state live in EditorContext; the panels in src/editor/panels;
// every user action is a registered command (EditorCommands.cpp). This class: the hooks, the ImGui backends, the editor
// camera's input, the frame's workspace (Workspace.cpp: menus, toolbar, status bar, dock layout) and the test host.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "app/game/EditorHooks.hpp"
#include "editor/Agent.hpp"
#include "editor/EditorContext.hpp"
#include "editor/EditorTest.hpp"

struct ImDrawData;

namespace ou::editor {

class EditorApp final : public app::EditorHooks, public EditorTest::Host {
public:
    // `gameDir`: the game directory (main.cpp: --game-dir, else the configured one); projects may not live inside it.
    EditorApp(LogCapture* log, std::optional<EditorTest> test, std::filesystem::path gameDir = {});
    ~EditorApp() override;

    // The editor test's verdict once the loop ended: nullopt = no test; 0 passed, 1 failed / not finished.
    std::optional<int> testResult() const;
    // --spawn as given (unit frame): the Edit world's spawn, which Stop's fresh World loads with again.
    void setStartSpawn(std::optional<game::Spawn> spawn) { ctx_.editSpawn = spawn; }
    // --project DIR: opened when the editor starts (as File > Open Project).
    void setStartProject(std::filesystem::path dir) { startProject_ = std::move(dir); }
    // --layout PRESET / --theme ID (the launcher's Editor settings): applied when the editor starts.
    void setStartLayout(std::string preset) { startLayout_ = std::move(preset); }
    void setStartTheme(std::string id) { startTheme_ = std::move(id); }
    const CommandRegistry& commands() const { return ctx_.commands; } // --list-commands

    // ---- app::EditorHooks ----
    bool start(app::HostContext& host) override;
    void rendererChanging() override;
    void rendererChanged(app::HostContext& host) override;
    bool event(const SDL_Event& e) override;
    app::FrameControl control() override;
    void camera(render::Camera& cam) override;
    void ticked(const game::World& w) override { ctx_.runtime.ticked(w); }
    void frame(render::FrameOptions& fo, bool loading) override;
    // The window's close (SDL_EVENT_QUIT): with unsaved changes Save / Don't Save / Cancel first (false: keep running).
    bool closeRequested() override;
    void shutdown() override;

    // ---- EditorTest::Host ----
    std::optional<nlohmann::json> probe(const std::string& name) override;
    std::string run(const nlohmann::json& step) override;

private:
    enum class Backend : uint8_t { None, OpenGL, Vulkan };
    bool initBackends();
    void shutdownBackends();
    // Workspace.cpp
    void applyStyle();
    void registerCommands(); // EditorCommands.cpp
    void drawUi();
    void drawMenuBar();
    void drawToolbar();
    void drawStatusBar();
    void buildDefaultLayout(unsigned dockId);
    void drawAbout();
    void drawProjectUi(); // ProjectUi.cpp
    void drawStartScreen(); // ProjectUi.cpp
    void meshVisibility(render::FrameOptions& fo);
    void updateTitle();
    void selectionLines(render::FrameOptions& fo); // overlays + selection (EditorContext::overlayLines)

    EditorContext ctx_;
    std::optional<EditorTest> test_;
    Backend backend_ = Backend::None;
    void* descriptorPool_ = nullptr; // VkDescriptorPool (Vulkan backend)
    uint32_t colorFormat_ = 0;       // VkFormat the pipeline renders to
    bool imguiReady_ = false;
    std::string iniPath_;
    std::vector<std::string> focusTabs_; // panels brought to the front after a default layout (Workspace.cpp)
    int focusDelay_ = 0;                 // frames before that

    glm::vec2 mouseDelta_{0};
    float wheel_ = 0;
    uint64_t lastCameraNs_ = 0;

    std::vector<render::DebugLine> lines_[2];
    std::vector<render::MeshOpacity> opacity_[2]; // editor-hidden instances' meshes (alternate frames' storage)
    uint64_t markScene_ = 0;              // HostContext::sceneVersion at the editor test's last mark
    uint64_t markFrames_ = 0;             // EditorContext::frames at the last mark (frameMs.sinceMark)
    std::optional<std::filesystem::path> startProject_;
    std::optional<std::string> startLayout_, startTheme_;
    std::optional<glm::vec2> testMouse_; // where the editor test's last mouse move put the pointer
    size_t overlayLines_ = 0;
    size_t hiddenMeshes_ = 0;                      // of them, the last frame's
    std::string title_;                            // the window title set last
    std::string dialogDir_, dialogName_, dialogError_; // the New / Open Project dialog
    ImDrawData* drawData_ = nullptr;
    std::unique_ptr<AgentServices> agent_; // the agent bridge (Agent.hpp); its session is off until started
};

} // namespace ou::editor
