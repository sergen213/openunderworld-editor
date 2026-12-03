// The editor application (docs/ARCHITECTURE.md §5): app::EditorHooks on ou-game's own host loop. Dear ImGui (docking)
// draws through the engine renderer's native UI pass (FrameOptions::nativeUi: ImGui_ImplVulkan with dynamic rendering
// or ImGui_ImplOpenGL3), on the engine's SDL3 window; the 3D scene renders into the Viewport panel
// (FrameOptions::sceneRect). The services and session state live in EditorContext; the panels in src/editor/panels;
// every user action is a registered command (EditorCommands.cpp). This class: the hooks, the ImGui backends, the editor
// camera's input, the frame's workspace (Workspace.cpp: menus, toolbar, status bar, dock layout) and the test host.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "app/game/EditorHooks.hpp"
#include "editor/EditorContext.hpp"
#include "editor/EditorTest.hpp"

struct ImDrawData;

namespace ou::editor {

class EditorApp final : public app::EditorHooks, public EditorTest::Host {
public:
    // `gameDir`: --game-dir as given (projects may not live inside it); empty when the config supplied it.
    EditorApp(LogCapture* log, std::optional<EditorTest> test, std::filesystem::path gameDir = {});
    ~EditorApp() override;

    // The editor test's verdict once the loop ended: nullopt = no test; 0 passed, 1 failed / not finished.
    std::optional<int> testResult() const;
    // --spawn as given (unit frame): the Edit world's spawn, which Stop's fresh World loads with again.
    void setStartSpawn(std::optional<game::Spawn> spawn) { ctx_.editSpawn = spawn; }

    // ---- app::EditorHooks ----
    bool start(app::HostContext& host) override;
    void rendererChanging() override;
    void rendererChanged(app::HostContext& host) override;
    bool event(const SDL_Event& e) override;
    app::FrameControl control() override;
    void camera(render::Camera& cam) override;
    void ticked(const game::World& w) override { ctx_.runtime.ticked(w); }
    void openLog(Severity s); // the status bar counters
    void frame(render::FrameOptions& fo, bool loading) override;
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
    void meshVisibility(render::FrameOptions& fo);
    void updateTitle();
    void selectionLines(render::FrameOptions& fo); // overlays + selection (EditorContext::overlayLines)
    // EditorTestEdit.cpp: the project / edit steps and probes (nullopt: not one of them)
    std::optional<std::string> editStep(const std::string& d, const nlohmann::json& step);
    std::optional<nlohmann::json> editProbe(const std::string& name);
    // EditorTestContent.cpp: the Content Browser / asset catalog steps and probes
    std::optional<std::string> contentStep(const std::string& d, const nlohmann::json& step);
    std::optional<nlohmann::json> contentProbe(const std::string& name);
    // EditorTestPie.cpp: Play in Editor steps and probes (nullopt: not one of them)
    std::optional<std::string> pieStep(const std::string& d, const nlohmann::json& step);
    std::optional<nlohmann::json> pieProbe(const std::string& name);
    // EditorTestGameplay.cpp: event graph / interaction steps and probes (nullopt: not one of them)
    std::optional<std::string> gameplayStep(const std::string& d, const nlohmann::json& step);
    std::optional<nlohmann::json> gameplayProbe(const std::string& name);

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
    uint64_t markNs_ = 0;                 // SDL_GetTicksNS() at the editor test's last mark (pie.tickRate)
    std::optional<glm::vec2> testMouse_; // where the editor test's last mouse move put the pointer
    size_t overlayLines_ = 0;
    size_t hiddenMeshes_ = 0;                      // of them, the last frame's
    std::string title_;                            // the window title set last
    std::string dialogDir_, dialogName_, dialogError_; // the New / Open Project dialog
    ImDrawData* drawData_ = nullptr;
};

} // namespace ou::editor
