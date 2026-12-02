// The editor application (docs/ARCHITECTURE.md §5): app::EditorHooks on ou-game's own host loop. Dear ImGui (docking)
// draws through the engine renderer's native UI pass (FrameOptions::nativeUi: ImGui_ImplVulkan with dynamic rendering
// or ImGui_ImplOpenGL3), on the engine's SDL3 window; the 3D scene renders into the Viewport panel
// (FrameOptions::sceneRect). The services and session state live in EditorContext; the panels in src/editor/panels;
// every user action is a registered command (EditorCommands.cpp). This class: the hooks, the ImGui backends, the editor
// camera's input, the frame's workspace (Workspace.cpp: menus, toolbar, status bar, dock layout) and the test host.
#pragma once

#include <cstdint>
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
    EditorApp(LogCapture* log, std::optional<EditorTest> test);
    ~EditorApp() override;

    // The editor test's verdict once the loop ended: nullopt = no test; 0 passed, 1 failed / not finished.
    std::optional<int> testResult() const;

    // ---- app::EditorHooks ----
    bool start(app::HostContext& host) override;
    void rendererChanging() override;
    void rendererChanged(app::HostContext& host) override;
    bool event(const SDL_Event& e) override;
    app::FrameControl control() override;
    void camera(render::Camera& cam) override;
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
    void selectionLines(render::FrameOptions& fo);

    EditorContext ctx_;
    std::optional<EditorTest> test_;
    Backend backend_ = Backend::None;
    void* descriptorPool_ = nullptr; // VkDescriptorPool (Vulkan backend)
    uint32_t colorFormat_ = 0;       // VkFormat the pipeline renders to
    bool imguiReady_ = false;
    std::string iniPath_;

    glm::vec2 mouseDelta_{0};
    float wheel_ = 0;
    uint64_t lastCameraNs_ = 0;

    std::vector<render::DebugLine> lines_[2];
    ImDrawData* drawData_ = nullptr;
};

} // namespace ou::editor
