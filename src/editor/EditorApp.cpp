// EditorApp: the hooks, the Dear ImGui backends on the engine's renderer, the editor camera's input, the test host.
#include "editor/EditorApp.hpp"
#include "editor/AgentChat.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <imgui.h>
#include <imgui_internal.h> // ImGuiWindow dock state (front.* probe)
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <vulkan/vulkan.h>

#include "formats/Formats.hpp"
#include "formats/Overrides.hpp"
#include "editor/GameWindow.hpp"
#include "editor/AnimEditor.hpp"
#include "editor/Layouts.hpp"
#include "editor/LevelTools.hpp"
#include "editor/Levels.hpp"
#include "editor/Organize.hpp"
#include "editor/Progress.hpp"
#include "editor/SearchEverywhere.hpp"
#include "editor/Themes.hpp"
#include "editor/UiImage.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

bool isInput(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN: case SDL_EVENT_KEY_UP: case SDL_EVENT_TEXT_INPUT: case SDL_EVENT_TEXT_EDITING:
    case SDL_EVENT_MOUSE_MOTION: case SDL_EVENT_MOUSE_BUTTON_DOWN: case SDL_EVENT_MOUSE_BUTTON_UP: case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: case SDL_EVENT_GAMEPAD_BUTTON_DOWN: case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return true;
    default:
        return false;
    }
}

// "Ctrl+Shift+P", "Alt+P", "F12", "Escape": key down and up as SDL events into the queue ("" = queued).
std::string pushKey(SDL_WindowID window, const std::string& chord) {
    SDL_Keymod mod = SDL_KMOD_NONE;
    std::string rest = chord;
    for (size_t plus; (plus = rest.find('+')) != std::string::npos && plus + 1 < rest.size(); rest.erase(0, plus + 1)) {
        const std::string m = rest.substr(0, plus);
        if (m == "Ctrl") mod |= SDL_KMOD_LCTRL;
        else if (m == "Shift") mod |= SDL_KMOD_LSHIFT;
        else if (m == "Alt") mod |= SDL_KMOD_LALT;
        else return "unknown modifier " + m;
    }
    const SDL_Scancode sc = SDL_GetScancodeFromName(rest.c_str());
    if (sc == SDL_SCANCODE_UNKNOWN) return "unknown key " + rest;
    for (const bool down : {true, false}) { // ImGui's input queue spreads the down and the up over two frames
        SDL_Event e{};
        e.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        e.key.windowID = window, e.key.scancode = sc, e.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
        e.key.mod = mod, e.key.down = down;
        if (!SDL_PushEvent(&e)) return std::string("SDL_PushEvent: ") + SDL_GetError();
    }
    return "";
}

std::optional<std::string> runModuleStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    for (const auto& m : testModules())
        if (m.step)
            if (auto r = m.step(c, d, s)) return r;
    return std::nullopt;
}

} // namespace

EditorApp::EditorApp(LogCapture* log, std::optional<EditorTest> test, std::filesystem::path gameDir) : test_(std::move(test)) {
    ctx_.log = log, ctx_.gameDir = std::move(gameDir);
    ctx_.panels = makePanels();
    registerCommands();
    registerRenderCommands(ctx_.commands);
    registerOrganizeCommands(ctx_.commands);
    registerLevelCommands(ctx_.commands);
    registerLayoutCommands(ctx_.commands);
    registerThemeCommands(ctx_.commands);
    registerSearchCommands(ctx_.commands);
    registerAgentCommands(ctx_.commands);
    agent_ = std::make_unique<AgentServices>(ctx_, *this);
    ctx_.agent = agent_.get();
    registerAnimEditCommands(ctx_.commands);
}
EditorApp::~EditorApp() { shutdown(); }

std::optional<int> EditorApp::testResult() const {
    if (!test_) return std::nullopt;
    return test_->passed() ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------------------------- hooks

bool EditorApp::start(app::HostContext& host) {
    ctx_.host = &host;
    ctx_.editUnit = host.world->currentUnit().data.name; // the startup World: loaded there (with --spawn's editSpawn)
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    ctx_.prefs.load();
    iniPath_ = (Preferences::configDir() / "imgui.ini").string();
    // Saved only with the preferences (shutdown, File > Save All), never by ImGui's 5 s timer: after a crash the layout and
    // the panels' visibility (prefs) are from the same moment, so no default-visible panel comes back floating.
    io.IniFilename = nullptr;
    ImGui::LoadIniSettingsFromDisk(iniPath_.c_str());
    if (startTheme_) ctx_.prefs.set("/theme", *startTheme_); // main.cpp checked it (parseTheme); kept as the preference
    if (startLayout_)
        if (const std::string why = applyPreset(ctx_, *startLayout_); !why.empty()) std::fprintf(stderr, "ou-editor: --layout: %s\n", why.c_str());
    applyStyle();
    for (const auto& p : ctx_.panels)
        if (p->closable()) p->visible = ctx_.prefs.get("/panels/" + p->id(), p->visible);
    ctx_.camera.speed = std::clamp(ctx_.prefs.get("/cameraSpeed", ctx_.camera.speed), EditorCamera::kMinSpeed, EditorCamera::kMaxSpeed);
    ctx_.loadViewSettings();
    startRendering(ctx_);
    ctx_.timeScale = std::clamp(ctx_.prefs.get("/timeScale", ctx_.timeScale), EditorContext::kMinTimeScale, EditorContext::kMaxTimeScale);
    if (!initBackends()) { // nothing of the UI stays (the renderer goes right after)
        ImGui::DestroyContext();
        return false;
    }
    imguiReady_ = true;
    ctx_.originals = edit::originalUnits(*host.bigfile);
    if (const auto list = host.bigfile->read("\\tr8\\pc-w\\objectlist.txt"))
        ctx_.objectList = formats::parseObjectList({reinterpret_cast<const char*>(list->data()), list->size()});
    const auto& c = host.world->camera(); // the editor camera starts where the game's is
    ctx_.camera.lookAt(c.position, c.target);
    lastCameraNs_ = SDL_GetTicksNS();
    SDL_SetWindowTitle(host.window, "OpenUnderworld Editor");
    std::fprintf(stderr, "ou-editor: started (%s, UI %s), config %s\n", host.rendererName.c_str(),
                 backend_ == Backend::Vulkan ? "Vulkan" : backend_ == Backend::OpenGL ? "OpenGL" : "not drawn: the renderer has no native UI pass",
                 Preferences::configDir().string().c_str());
    if (startProject_) {
        if (const std::string why = ctx_.openProject(*startProject_); !why.empty()) {
            std::fprintf(stderr, "ou-editor: error: --project %s: %s\n", startProject_->c_str(), why.c_str());
            ctx_.notify.error(why);
        }
    } else if (!test_) { // an editor test opens it by command (file.start-screen) when it wants it
        ctx_.startScreen = ctx_.prefs.get("/startScreen", true);
    }
    return true;
}

bool EditorApp::initBackends() {
    const render::NativeUi ui = ctx_.host->renderer->nativeUi();
    UiImage::backendStarted(); // preview images of the old backend (and their sets) are gone
    if (ui.api == render::NativeUi::Api::Vulkan) {
        backend_ = Backend::Vulkan;
        ImGui_ImplSDL3_InitForVulkan(ctx_.host->window);
        const VkDevice device = VkDevice(ui.device);
        // the editor's own pool: ImGui's font atlas and any later UI textures
        const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64};
        VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, pci.maxSets = 64, pci.poolSizeCount = 1, pci.pPoolSizes = &size;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        if (vkCreateDescriptorPool(device, &pci, nullptr, &pool) != VK_SUCCESS) {
            std::fprintf(stderr, "ou-editor: error: Vulkan descriptor pool for the UI\n");
            return false;
        }
        descriptorPool_ = pool;
        colorFormat_ = ui.colorFormat;
        ImGui_ImplVulkan_InitInfo ii{};
        ii.ApiVersion = VK_API_VERSION_1_3;
        ii.Instance = VkInstance(ui.instance), ii.PhysicalDevice = VkPhysicalDevice(ui.physicalDevice), ii.Device = device;
        ii.QueueFamily = ui.queueFamily, ii.Queue = VkQueue(ui.queue), ii.DescriptorPool = pool;
        ii.MinImageCount = std::max(2u, ui.minImageCount), ii.ImageCount = std::max(ii.MinImageCount, ui.imageCount);
        ii.UseDynamicRendering = true;
        ii.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        auto& r = ii.PipelineInfoMain.PipelineRenderingCreateInfo; // NativeUi contract: one colour attachment, no depth
        r = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        r.colorAttachmentCount = 1, r.pColorAttachmentFormats = reinterpret_cast<const VkFormat*>(&colorFormat_);
        if (!ImGui_ImplVulkan_Init(&ii)) {
            std::fprintf(stderr, "ou-editor: error: ImGui Vulkan backend init failed\n");
            return false;
        }
    } else if (ui.api == render::NativeUi::Api::OpenGL) {
        backend_ = Backend::OpenGL;
        ImGui_ImplSDL3_InitForOpenGL(ctx_.host->window, SDL_GL_GetCurrentContext());
        if (!ImGui_ImplOpenGL3_Init("#version 450")) {
            std::fprintf(stderr, "ou-editor: error: ImGui OpenGL backend init failed\n");
            return false;
        }
    } else {
        backend_ = Backend::None; // the layout and input still work; nothing is drawn
        ImGui_ImplSDL3_InitForOther(ctx_.host->window);
    }
    return true;
}

void EditorApp::shutdownBackends() {
    if (backend_ == Backend::Vulkan) {
        render::Renderer& r = *ctx_.host->renderer;
        r.withQueue([&] {
            vkDeviceWaitIdle(VkDevice(r.nativeUi().device)); // frames in flight may still use the UI
            ImGui_ImplVulkan_Shutdown();
            vkDestroyDescriptorPool(VkDevice(r.nativeUi().device), VkDescriptorPool(descriptorPool_), nullptr);
        });
        descriptorPool_ = nullptr;
    } else if (backend_ == Backend::OpenGL) {
        ImGui_ImplOpenGL3_Shutdown();
    }
    ImGui_ImplSDL3_Shutdown();
    backend_ = Backend::None;
}

void EditorApp::rendererChanging() {
    if (imguiReady_) shutdownBackends();
}

void EditorApp::rendererChanged(app::HostContext& host) {
    ctx_.host = &host;
    if (imguiReady_ && !initBackends()) std::fprintf(stderr, "ou-editor: error: the UI could not start on the new renderer\n");
    ctx_.sceneRect.reset();
}

bool EditorApp::closeRequested() { return !imguiReady_ || ctx_.requestClose(); }

void EditorApp::shutdown() {
    if (test_ && !test_->done() && test_->endedByQuit()) { // the scenario's last step quit the editor (Don't Save)
        for (const auto& f : test_->failures()) std::printf("editor-test: FAIL %s\n", f.c_str());
        std::printf("editor-test: %s %s (the last step quit the editor)\n", test_->name().c_str(), test_->passed() ? "PASSED" : "FAILED");
    }
    if (agent_) agent_->stopSession(); // before the World and the project go
    if (!imguiReady_) return;
    imguiReady_ = false;
    if (ctx_.dirty() && !ctx_.discardOnExit) { // the window was closed (or the run ended) with unsaved edits: kept for recovery
        ctx_.autosave();
        std::fprintf(stderr, "ou-editor: warning: %s had unsaved changes: autosaved to %s (offered on the next open)\n",
                     ctx_.project->name().c_str(), (ctx_.project->dir() / ".autosave").c_str());
    }
    ctx_.edits.reset(), ctx_.project.reset(); // before the World goes
    formats::clearUnitOverrides();
    anim::clearAnimOverrides();
    for (const auto& p : ctx_.panels)
        if (p->closable()) ctx_.prefs.set("/panels/" + p->id(), p->visible);
    ctx_.saveViewSettings();
    ctx_.prefs.set("/cameraSpeed", ctx_.camera.speed), ctx_.prefs.set("/timeScale", ctx_.timeScale);
    ctx_.prefs.save();
    ImGui::SaveIniSettingsToDisk(iniPath_.c_str());
    shutdownBackends();
    if (agent_) agent_->chat->dropTextures(); // the chat's screenshot thumbnails leave the ImGui context
    ctx_.content.reset(); // its threads end; the thumbnail atlas leaves the ImGui context (its GPU copy went above)
    ctx_.levelTools.reset(); // the palette scan's workers read the host's bigfile: joined before the host frees it
    ImGui::DestroyContext();
    std::fflush(stdout);
}

bool EditorApp::event(const SDL_Event& e) {
    if (!imguiReady_) return false;
    const bool input = isInput(e);
    // Play with the viewport holding the game's input: the game gets it all but Esc (stop) and Shift+F1 (release).
    if (ctx_.mode == Mode::Play && ctx_.gameInput) {
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
            if (e.key.scancode == SDL_SCANCODE_ESCAPE) return ctx_.commands.execute("play.stop", ctx_), true;
            if (e.key.scancode == SDL_SCANCODE_F1 && (e.key.mod & SDL_KMOD_SHIFT)) return ctx_.gameInput = false, true;
        }
        if (!input) ImGui_ImplSDL3_ProcessEvent(&e);
        return false;
    }
    ImGui_ImplSDL3_ProcessEvent(&e);
    switch (e.type) { // the viewport's camera controls
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (!ctx_.viewportHovered) break;
        if (ctx_.mode == Mode::Play && e.button.button == SDL_BUTTON_LEFT) ctx_.gameInput = true; // click into the game
        else if (e.button.button == SDL_BUTTON_RIGHT) ctx_.flying = true;
        else if (e.button.button == SDL_BUTTON_MIDDLE) ctx_.panning = true;
        else if (e.button.button == SDL_BUTTON_LEFT && (SDL_GetModState() & SDL_KMOD_ALT)) ctx_.orbiting = true;
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.button == SDL_BUTTON_RIGHT) ctx_.flying = false;
        if (e.button.button == SDL_BUTTON_MIDDLE) ctx_.panning = false;
        if (e.button.button == SDL_BUTTON_LEFT) ctx_.orbiting = false;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (ctx_.flying || ctx_.panning || ctx_.orbiting) mouseDelta_ += glm::vec2(e.motion.xrel, e.motion.yrel);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (ctx_.viewportHovered || ctx_.flying) wheel_ += e.wheel.y;
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        ctx_.flying = ctx_.panning = ctx_.orbiting = false;
        break;
    default:
        break;
    }
    return input; // keyboard, mouse and pads are the editor's outside Play
}

app::FrameControl EditorApp::control() {
    app::FrameControl c;
    const bool play = ctx_.mode == Mode::Play;
    c.tick = ctx_.mode != Mode::Edit && !ctx_.paused;
    c.step = std::exchange(ctx_.stepPending, false);
    c.timeScale = ctx_.timeScale;
    c.playerInput = play && ctx_.gameInput;
    c.freeCamera = !play;
    c.relativeMouse = (play && ctx_.gameInput) || ctx_.flying || ctx_.orbiting;
    return c;
}

void EditorApp::camera(render::Camera& cam) {
    const uint64_t now = SDL_GetTicksNS();
    const float dt = std::min(0.1f, float(double(now - lastCameraNs_) * 1e-9));
    lastCameraNs_ = now;
    if (ctx_.mode == Mode::Play) { // the game's camera; the editor camera waits where it was
        mouseDelta_ = {}, wheel_ = 0;
        return;
    }
    EditorCamera& c = ctx_.camera;
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (ctx_.flying) {
        c.look(mouseDelta_);
        const glm::vec3 axes{float(keys[SDL_SCANCODE_D]) - float(keys[SDL_SCANCODE_A]), float(keys[SDL_SCANCODE_W]) - float(keys[SDL_SCANCODE_S]),
                             float(keys[SDL_SCANCODE_E]) - float(keys[SDL_SCANCODE_Q])};
        c.fly(axes, dt * (keys[SDL_SCANCODE_LSHIFT] ? 4.0f : 1.0f));
        if (wheel_ != 0) c.scaleSpeed(wheel_);
    } else if (ctx_.orbiting) {
        c.orbit(mouseDelta_);
    } else if (ctx_.panning) {
        c.pan(mouseDelta_, ctx_.viewportRect[3]);
    } else if (wheel_ != 0) {
        c.dolly(wheel_);
    }
    mouseDelta_ = {}, wheel_ = 0;
    cam = c.camera(cam);
    ctx_.viewCamera = cam;
}

void EditorApp::frame(render::FrameOptions& fo, bool loading) {
    if (!imguiReady_) return;
    if (!loading && test_ && !test_->done() && test_->frame(*this)) { // the scenario's verdict ends the run
        for (const auto& f : test_->failures()) std::printf("editor-test: FAIL %s\n", f.c_str());
        std::printf("editor-test: %s %s\n", test_->name().c_str(), test_->passed() ? "PASSED" : "FAILED");
        std::fflush(stdout);
        ctx_.host->quit();
    }
    if (!loading) agent_->pump(); // the agent's tool calls, between frames like a test step
    applyPendingLayout(ctx_); // a saved layout's docking, between frames (Layouts.hpp)
    if (backend_ == Backend::Vulkan) ImGui_ImplVulkan_NewFrame();
    else if (backend_ == Backend::OpenGL) ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (loading) { // the World is mid-load: no panels reading it
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2}, ImGuiCond_Always, {0.5f, 0.5f});
        ImGui::Begin("##loading", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        if (progressTasks(ctx_).empty()) ImGui::TextUnformatted("Loading level...");
        else drawProgress(ctx_); // "Loading level <unit>" with a bar (Progress.hpp)
        ImGui::End();
    } else {
        ctx_.panelLines.clear();
        drawUi();
    }
    ImGui::Render();
    drawData_ = ImGui::GetDrawData();
    if (backend_ == Backend::Vulkan && drawData_->Textures) { // uploads submit to the queue: under the backend's lock
        const bool pending = std::ranges::any_of(*drawData_->Textures, [](const ImTextureData* t) { return t->Status != ImTextureStatus_OK; });
        if (pending) // most frames upload nothing: no lock then
            ctx_.host->renderer->withQueue([&] {
                for (ImTextureData* tex : *drawData_->Textures)
                    if (tex->Status != ImTextureStatus_OK) ImGui_ImplVulkan_UpdateTexture(tex);
            });
    }
    if (!loading) {
        ++ctx_.frames;
        ctx_.runtime.frame(ImGui::GetIO().DeltaTime * 1000.0, ctx_.host->drawMs);
        fo.sceneRect = ctx_.sceneRect;
        fo.overlay = {}; // the status bar has it
        if (ctx_.mode != Mode::Play) fo.ui = {}; // HUD and menus are the game's, in Play
        renderFrame(ctx_, fo);
        selectionLines(fo);
        meshVisibility(fo);
        updateTitle();
        ctx_.updateGameplay();
        pollGameWindow(ctx_);
    }
    if (backend_ != Backend::None)
        fo.nativeUi = [b = backend_, dd = drawData_](void* cmd) { // per presented image (frame generation: twice)
            if (b == Backend::Vulkan) ImGui_ImplVulkan_RenderDrawData(dd, VkCommandBuffer(cmd));
            else ImGui_ImplOpenGL3_RenderDrawData(dd);
        };
}

void EditorApp::meshVisibility(render::FrameOptions& fo) {
    hiddenMeshes_ = 0;
    if (!ctx_.project) return;
    auto& list = opacity_[ctx_.frames & 1];
    list.assign(fo.meshOpacity.begin(), fo.meshOpacity.end());
    const size_t base = list.size();
    for (const auto& [unit, doc] : ctx_.project->documents())
        for (const auto& [local, m] : doc.section("editor").items())
            if (m.is_object() && (m.value("hidden", false) || hiddenByLayer(ctx_, m)))
                if (const auto k = edit::Key::parseLocal(unit, local))
                    if (const edit::Instance* in = ctx_.instances.find(*k))
                        for (const size_t mesh : in->meshes) list.push_back({uint32_t(mesh), 0.0f});
    hiddenMeshes_ = list.size() - base;
    if (hiddenMeshes_) fo.meshOpacity = list;
}

void EditorApp::updateTitle() {
    std::string t = "OpenUnderworld Editor";
    if (ctx_.project) t += " - " + ctx_.project->name() + (ctx_.dirty() ? "*" : "");
    if (t != title_) SDL_SetWindowTitle(ctx_.host->window, t.c_str()), title_ = std::move(t);
}

void EditorApp::selectionLines(render::FrameOptions& fo) {
    if (ctx_.mode == Mode::Play) return;
    auto& lines = lines_[ctx_.frames & 1]; // the GL backend caches line uploads by pointer and size: alternate buffers
    lines.assign(fo.debugLines.begin(), fo.debugLines.end());
    ctx_.overlayLines(lines);
    renderOverlayLines(ctx_, lines);
    overlayLines_ = lines.size() - fo.debugLines.size();
    if (overlayLines_) fo.debugLines = lines;
}
// ------------------------------------------------------------------------------------------------------------ test host

std::optional<nlohmann::json> EditorApp::probe(const std::string& name) {
    const auto& w = *ctx_.host->world;
    if (name == "mode") return ctx_.mode == Mode::Edit ? "edit" : ctx_.mode == Mode::Play ? "play" : "simulate";
    if (name == "paused") return ctx_.paused;
    if (name == "unit") return w.currentUnit().data.name;
    if (name == "loadedUnits") return w.units().size();
    if (name == "selection") {
        const edit::Key* k = ctx_.selection.primary();
        return k && k->kind == edit::Kind::Intro ? k->id : -1;
    }
    if (name == "selection.count") return ctx_.selection.keys().size();
    if (name == "selection.distance") { // editor camera to the primary (-1: none)
        const auto at = ctx_.selectionPosition();
        return at ? glm::distance(*at, ctx_.camera.position) : -1.0f;
    }
    if (name == "palette") return ctx_.commands.paletteOpen();
    if (name == "overlayLines") return overlayLines_; // overlay + selection lines the last frame drew
    if (name == "hiddenMeshes") return hiddenMeshes_; // meshes the last frame drew at opacity 0 (editor-hidden instances)
    if (name == "fps") return ImGui::GetIO().Framerate; // Dear ImGui's moving average over the last 60 frames
    if (name == "frameMs.sinceMark") { // mean wall time per editor frame since the last mark
        const uint64_t n = ctx_.frames - markFrames_;
        return n ? double(SDL_GetTicksNS() - ctx_.markNs) * 1e-6 / double(n) : 0.0;
    }
    if (name == "frames") return ctx_.frames;
    if (name == "ticks") return w.ticks();
    if (name == "ticks.sinceMark") return w.ticks() - ctx_.markTicks;
    if (name == "scene.sinceMark") return ctx_.host->sceneVersion - markScene_; // render scene uploads since the last mark
    if (name == "ticks.sincePlay") return int64_t(w.ticks()) - int64_t(ctx_.playTicks); // 0 after Stop: restored
    if (name == "sceneMeshes") return ctx_.host->scene->meshes.size();
    if (name == "camera.x") return ctx_.camera.position.x;
    if (name == "camera.y") return ctx_.camera.position.y;
    if (name == "camera.z") return ctx_.camera.position.z;
    if (name == "camera.yawDeg") return glm::degrees(ctx_.camera.yaw);
    if (name == "camera.speed") return ctx_.camera.speed;
    if (name == "viewport.width") return ctx_.sceneRect ? ctx_.sceneRect->width : 0;
    if (name == "viewport.height") return ctx_.sceneRect ? ctx_.sceneRect->height : 0;
    for (const auto& m : testModules())
        if (m.probe)
            if (auto v = m.probe(ctx_, name)) return v;
    if (name.starts_with("panel."))
        if (const Panel* p = ctx_.panel(name.substr(6))) return p->visible;
    if (name.starts_with("front.")) { // the panel's tab is the one its dock node shows
        const ImGuiWindow* w = ImGui::FindWindowByName(name.substr(6).c_str());
        return w && w->DockIsActive && w->DockTabIsVisible && !w->Hidden;
    }
    return std::nullopt;
}

std::string EditorApp::run(const nlohmann::json& s) {
    const std::string d = s["do"];
    if (d == "open-level") {
        std::optional<game::Spawn> sp;
        if (s.contains("spawn")) sp = game::Spawn{{s["spawn"][0].get<float>(), s["spawn"][1].get<float>(), s["spawn"][2].get<float>()},
                                                  glm::radians(s["spawn"][3].get<float>())};
        ctx_.openLevel(s["unit"], sp);
    } else if (d == "set-camera") {
        const auto v = [&](const char* k) { return glm::vec3(s[k][0].get<float>(), s[k][1].get<float>(), s[k][2].get<float>()); };
        ctx_.camera.lookAt(v("position"), v("target"));
    } else if (d == "select-uid") {
        ctx_.refreshInstances();
        const auto k = ctx_.instances.keyForUid(s["uid"].get<int32_t>());
        if (!k) return "no instance " + std::to_string(s["uid"].get<int32_t>()) + " in the loaded units";
        if (s.value("toggle", false)) ctx_.selection.toggle(*k);
        else ctx_.selection.select(*k);
    } else if (d == "toggle-panel") {
        Panel* p = ctx_.panel(s["panel"].get<std::string>());
        if (!p || !p->closable()) return "no panel " + s["panel"].get<std::string>();
        p->visible = s.contains("open") ? s["open"].get<bool>() : !p->visible;
    } else if (auto r = runModuleStep(ctx_, d, s)) {
        return *r;
    } else if (d == "command") { // a registered command, as a menu / shortcut / the palette runs it
        return ctx_.commands.execute(s["id"], ctx_);
    } else if (d == "play" || d == "simulate") {
        return ctx_.play(d == "play" ? Mode::Play : Mode::Simulate);
    } else if (d == "pause") {
        if (ctx_.mode == Mode::Edit) return "not playing";
        ctx_.togglePause();
    } else if (d == "step") {
        if (ctx_.mode == Mode::Edit || !ctx_.paused) return "step needs a paused session";
        ctx_.stepPending = true;
    } else if (d == "stop") {
        if (ctx_.mode == Mode::Edit) return "not playing";
        ctx_.stop();
    } else if (d == "mark") {
        ctx_.markTicks = ctx_.host->world->ticks(), markScene_ = ctx_.host->sceneVersion, ctx_.markNs = SDL_GetTicksNS();
        markFrames_ = ctx_.frames;
    } else if (d == "mouse") { // real SDL events into the queue: the next frame's poll takes them through event()
        SDL_Event e{};
        const SDL_WindowID id = SDL_GetWindowID(ctx_.host->window);
        float mx = 0, my = 0;
        SDL_GetMouseState(&mx, &my);
        if (testMouse_) mx = testMouse_->x, my = testMouse_->y; // the queue may not have reached SDL's state yet
        const auto& vr = ctx_.viewportRect;
        if (s.contains("to")) { // the viewport's centre, a fraction of it, or a point `pixels` along a gizmo axis
            glm::vec2 to{vr[0] + vr[2] / 2, vr[1] + vr[3] / 2};
            if (s["to"].is_array()) {
                to = {vr[0] + s["to"][0].get<float>() * vr[2], vr[1] + s["to"][1].get<float>() * vr[3]};
            } else if (const std::string t = s["to"]; t.starts_with("gizmo-")) {
                const auto m = ctx_.gizmoMatrix();
                if (!m || t.size() != 7 || t[6] < 'x' || t[6] > 'z') return "no gizmo axis " + t;
                glm::vec3 axis = glm::normalize(glm::vec3((*m)[t[6] - 'x']));
                if (!ctx_.view.local) axis = glm::vec3(0), axis[t[6] - 'x'] = 1;
                const auto p0 = ctx_.toScreen(glm::vec3((*m)[3])), p1 = ctx_.toScreen(glm::vec3((*m)[3]) + axis * 10.0f);
                if (!p0 || !p1) return std::string("the gizmo is off screen");
                const glm::vec2 dir = glm::normalize(*p1 - *p0);
                // "pixels": that far from the gizmo's centre; "along": that far from the mouse (a drag along the axis)
                to = s.contains("along") ? glm::vec2(mx, my) + dir * s["along"].get<float>() : *p0 + dir * s.value("pixels", 40.0f);
            } else if (t != "viewport") {
                return "unknown mouse target " + t;
            }
            e.type = SDL_EVENT_MOUSE_MOTION, e.motion.windowID = id;
            e.motion.x = to.x, e.motion.y = to.y;
            e.motion.xrel = e.motion.x - mx, e.motion.yrel = e.motion.y - my;
            testMouse_ = to;
        } else if (s.contains("button")) {
            const std::string b = s["button"];
            e.type = s.value("down", true) ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
            e.button.windowID = id, e.button.down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN, e.button.clicks = 1;
            e.button.button = b == "left" ? SDL_BUTTON_LEFT : b == "middle" ? SDL_BUTTON_MIDDLE : SDL_BUTTON_RIGHT;
            e.button.x = mx, e.button.y = my;
        } else if (s.contains("wheel")) {
            e.type = SDL_EVENT_MOUSE_WHEEL, e.wheel.windowID = id, e.wheel.y = s["wheel"].get<float>(), e.wheel.mouse_x = mx, e.wheel.mouse_y = my;
        } else {
            e.type = SDL_EVENT_MOUSE_MOTION, e.motion.windowID = id;
            e.motion.xrel = s.value("dx", 0.0f), e.motion.yrel = s.value("dy", 0.0f), e.motion.x = mx, e.motion.y = my;
        }
        if (!SDL_PushEvent(&e)) return std::string("SDL_PushEvent: ") + SDL_GetError();
    } else if (d == "key") { // a key chord as SDL events (down then up), e.g. "Ctrl+Shift+P", "F12"
        return pushKey(SDL_GetWindowID(ctx_.host->window), s["key"].get<std::string>());
    } else if (d == "screenshot") {
        ctx_.host->screenshot(s["path"].get<std::string>());
    }
    return "";
}

} // namespace ou::editor
