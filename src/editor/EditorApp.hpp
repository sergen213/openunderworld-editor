// The editor application (docs/ARCHITECTURE.md §5): app::EditorHooks on ou-game's own host loop. Dear ImGui (docking)
// draws through the engine renderer's native UI pass (FrameOptions::nativeUi: ImGui_ImplVulkan with dynamic rendering
// or ImGui_ImplOpenGL3), on the engine's SDL3 window; the 3D scene renders into the Viewport panel
// (FrameOptions::sceneRect). Modes: Edit (the world does not tick, editor camera), Play (the world ticks with game input
// from the viewport, game camera; Stop restores the world as it was at Play), Simulate (the world ticks without player
// input, editor camera; Stop restores too).
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "app/game/EditorHooks.hpp"
#include "editor/EditorCamera.hpp"
#include "editor/EditorTest.hpp"
#include "editor/LogCapture.hpp"

struct ImDrawData;

namespace ou::editor {

class EditorApp final : public app::EditorHooks, public EditorTest::Host {
public:
    enum class Mode : uint8_t { Edit, Play, Simulate };
    enum Panel : uint8_t { Outliner, Details, ContentBrowser, Log, WorldSettings, kPanels };
    static constexpr std::array<const char*, kPanels> kPanelNames{"Outliner", "Details", "Content Browser", "Log", "World Settings"};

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
    void loadPreferences();
    void savePreferences() const;
    void applyStyle();
    // modes
    std::string play(Mode m); // "" = started
    void stop();
    void togglePause();
    // UI
    void drawUi();
    void drawMenuBar();
    void drawToolbar();
    void drawStatusBar();
    void buildDefaultLayout(unsigned dockId);
    void drawViewport();
    void drawOutliner();
    void drawDetails();
    void drawContentBrowser();
    void drawLog();
    void drawWorldSettings();
    void drawAbout();
    void openLevel(const std::string& unit, std::optional<game::Spawn> spawn = std::nullopt);
    void focusSelection();
    const script::Object* selectedObject() const;
    struct IntroRow { // a loaded unit's intro (an instance placed in the level)
        int32_t uid = 0;
        uint16_t objectId = 0;
        uint32_t scriptId = 0;
        std::string unit, name; // objectlist.txt name
        glm::vec3 pos{0}, rot{0}, scale{1}, offset{0}; // world position, Euler radians, scale, its unit's offset
    };
    const IntroRow* selectedIntro() const;
    std::optional<glm::vec3> selectionPosition() const;
    void refreshIntros();
    void selectionLines(render::FrameOptions& fo);

    LogCapture* log_;
    std::optional<EditorTest> test_;
    app::HostContext* host_ = nullptr;
    Backend backend_ = Backend::None;
    void* descriptorPool_ = nullptr; // VkDescriptorPool (Vulkan backend)
    uint32_t colorFormat_ = 0;       // VkFormat the pipeline renders to
    bool imguiReady_ = false;

    Mode mode_ = Mode::Edit;
    bool paused_ = false, stepPending_ = false;
    bool gameInput_ = false; // Play: the viewport has the game's input (relative mouse); Shift+F1 releases it
    double timeScale_ = 1;
    std::optional<save::SaveGame> snapshot_; // the world at Play / Simulate (Stop restores it)

    EditorCamera cam_;
    bool flying_ = false, panning_ = false, orbiting_ = false;
    glm::vec2 mouseDelta_{0};
    float wheel_ = 0;
    uint64_t lastCameraNs_ = 0;

    // Viewport panel: its rectangle (logical window coordinates, last frame), hovered / focused, the scene rect sent
    std::array<float, 4> viewportRect_{0, 0, 0, 0};
    bool viewportHovered_ = false;
    std::optional<render::ScreenRect> sceneRect_;

    std::array<bool, kPanels> open_{true, true, true, true, true};
    bool resetLayout_ = false, showAbout_ = false, showMetrics_ = false;
    std::string iniPath_, prefsPath_;

    int32_t selection_ = -1; // intro unique id (= script object uid)
    std::map<std::string, std::vector<IntroRow>> intros_; // per loaded unit
    std::string introsKey_;
    std::string selectedUnit_;
    std::string outlinerFilter_, contentFilter_, logFilter_, openUnitText_;
    int chapterChoice_ = 0;
    std::map<uint16_t, std::string> objectList_; // objectlist.txt
    std::vector<LogLine> logLines_;
    size_t logFetched_ = 0;
    std::array<bool, 3> logShow_{true, true, true};
    bool logAutoScroll_ = true;

    std::vector<render::DebugLine> lines_[2];
    uint64_t frames_ = 0;  // editor frames drawn (not loading ones)
    uint64_t markTicks_ = 0;
    uint64_t playTicks_ = 0; // World::ticks() at the last Play / Simulate (the snapshot's)
    ImDrawData* drawData_ = nullptr;
};

} // namespace ou::editor
