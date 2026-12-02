// EditorApp: the hooks, the Dear ImGui backends on the engine's renderer, modes, the editor test host. Panels: Panels.cpp.
#include "editor/EditorApp.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <vulkan/vulkan.h>

#include "formats/Formats.hpp"
#include "save/Save.hpp"

namespace ou::editor {
namespace {

// $XDG_CONFIG_HOME/openunderworld-editor (absolute XDG_CONFIG_HOME only: a relative one is ignored, as the spec says)
std::filesystem::path configDir() {
    const char* x = std::getenv("XDG_CONFIG_HOME");
    if (x && *x == '/') return std::filesystem::path(x) / "openunderworld-editor";
    const char* home = std::getenv("HOME");
    return std::filesystem::path(home ? home : ".") / ".config" / "openunderworld-editor";
}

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

} // namespace

EditorApp::EditorApp(LogCapture* log, std::optional<EditorTest> test) : log_(log), test_(std::move(test)) {}
EditorApp::~EditorApp() { shutdown(); }

std::optional<int> EditorApp::testResult() const {
    if (!test_) return std::nullopt;
    return test_->passed() ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------------------------- hooks

bool EditorApp::start(app::HostContext& host) {
    host_ = &host;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    std::error_code ec;
    std::filesystem::create_directories(configDir(), ec);
    iniPath_ = (configDir() / "imgui.ini").string(), prefsPath_ = (configDir() / "editor.json").string();
    io.IniFilename = iniPath_.c_str();
    applyStyle();
    loadPreferences();
    if (!initBackends()) { // nothing of the UI stays (the renderer goes right after)
        ImGui::DestroyContext();
        return false;
    }
    imguiReady_ = true;
    if (const auto list = host.bigfile->read("\\tr8\\pc-w\\objectlist.txt"))
        objectList_ = formats::parseObjectList({reinterpret_cast<const char*>(list->data()), list->size()});
    const auto& c = host.world->camera(); // the editor camera starts where the game's is
    cam_.lookAt(c.position, c.target);
    lastCameraNs_ = SDL_GetTicksNS();
    SDL_SetWindowTitle(host.window, "OpenUnderworld Editor");
    std::fprintf(stderr, "ou-editor: started (%s, UI %s), config %s\n", host.rendererName.c_str(),
                 backend_ == Backend::Vulkan ? "Vulkan" : backend_ == Backend::OpenGL ? "OpenGL" : "not drawn: the renderer has no native UI pass",
                 configDir().string().c_str());
    return true;
}

bool EditorApp::initBackends() {
    const render::NativeUi ui = host_->renderer->nativeUi();
    if (ui.api == render::NativeUi::Api::Vulkan) {
        backend_ = Backend::Vulkan;
        ImGui_ImplSDL3_InitForVulkan(host_->window);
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
        ImGui_ImplSDL3_InitForOpenGL(host_->window, SDL_GL_GetCurrentContext());
        if (!ImGui_ImplOpenGL3_Init("#version 450")) {
            std::fprintf(stderr, "ou-editor: error: ImGui OpenGL backend init failed\n");
            return false;
        }
    } else {
        backend_ = Backend::None; // the layout and input still work; nothing is drawn
        ImGui_ImplSDL3_InitForOther(host_->window);
    }
    return true;
}

void EditorApp::shutdownBackends() {
    if (backend_ == Backend::Vulkan) {
        host_->renderer->withQueue([&] {
            vkDeviceWaitIdle(VkDevice(host_->renderer->nativeUi().device)); // frames in flight may still use the UI
            ImGui_ImplVulkan_Shutdown();
            vkDestroyDescriptorPool(VkDevice(host_->renderer->nativeUi().device), VkDescriptorPool(descriptorPool_), nullptr);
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
    host_ = &host;
    if (imguiReady_ && !initBackends()) std::fprintf(stderr, "ou-editor: error: the UI could not start on the new renderer\n");
    sceneRect_.reset();
}

void EditorApp::shutdown() {
    if (!imguiReady_) return;
    imguiReady_ = false;
    savePreferences();
    ImGui::SaveIniSettingsToDisk(iniPath_.c_str());
    shutdownBackends();
    ImGui::DestroyContext();
    std::fflush(stdout);
}

bool EditorApp::event(const SDL_Event& e) {
    if (!imguiReady_) return false;
    const bool input = isInput(e);
    // Play with the viewport holding the game's input: the game gets it all but Esc (stop) and Shift+F1 (release).
    if (mode_ == Mode::Play && gameInput_) {
        if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat) {
            if (e.key.scancode == SDL_SCANCODE_ESCAPE) return stop(), true;
            if (e.key.scancode == SDL_SCANCODE_F1 && (e.key.mod & SDL_KMOD_SHIFT)) return gameInput_ = false, true;
        }
        if (!input) ImGui_ImplSDL3_ProcessEvent(&e);
        return false;
    }
    ImGui_ImplSDL3_ProcessEvent(&e);
    switch (e.type) { // the viewport's camera controls
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (!viewportHovered_) break;
        if (mode_ == Mode::Play && e.button.button == SDL_BUTTON_LEFT) gameInput_ = true; // click into the game
        else if (e.button.button == SDL_BUTTON_RIGHT) flying_ = true;
        else if (e.button.button == SDL_BUTTON_MIDDLE) panning_ = true;
        else if (e.button.button == SDL_BUTTON_LEFT && (SDL_GetModState() & SDL_KMOD_ALT)) orbiting_ = true;
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e.button.button == SDL_BUTTON_RIGHT) flying_ = false;
        if (e.button.button == SDL_BUTTON_MIDDLE) panning_ = false;
        if (e.button.button == SDL_BUTTON_LEFT) orbiting_ = false;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (flying_ || panning_ || orbiting_) mouseDelta_ += glm::vec2(e.motion.xrel, e.motion.yrel);
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (viewportHovered_ || flying_) wheel_ += e.wheel.y;
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        flying_ = panning_ = orbiting_ = false;
        break;
    default:
        break;
    }
    return input; // keyboard, mouse and pads are the editor's outside Play
}

app::FrameControl EditorApp::control() {
    app::FrameControl c;
    c.tick = mode_ != Mode::Edit && !paused_;
    c.step = std::exchange(stepPending_, false);
    c.timeScale = timeScale_;
    c.playerInput = mode_ == Mode::Play && gameInput_;
    c.freeCamera = mode_ != Mode::Play;
    c.relativeMouse = (mode_ == Mode::Play && gameInput_) || flying_ || orbiting_;
    return c;
}

void EditorApp::camera(render::Camera& cam) {
    const uint64_t now = SDL_GetTicksNS();
    const float dt = std::min(0.1f, float(double(now - lastCameraNs_) * 1e-9));
    lastCameraNs_ = now;
    if (mode_ == Mode::Play) { // the game's camera; the editor camera waits where it was
        mouseDelta_ = {}, wheel_ = 0;
        return;
    }
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (flying_) {
        cam_.look(mouseDelta_);
        const glm::vec3 axes{float(keys[SDL_SCANCODE_D]) - float(keys[SDL_SCANCODE_A]), float(keys[SDL_SCANCODE_W]) - float(keys[SDL_SCANCODE_S]),
                             float(keys[SDL_SCANCODE_E]) - float(keys[SDL_SCANCODE_Q])};
        cam_.fly(axes, dt * (keys[SDL_SCANCODE_LSHIFT] ? 4.0f : 1.0f));
        if (wheel_ != 0) cam_.scaleSpeed(wheel_);
    } else if (orbiting_) {
        cam_.orbit(mouseDelta_);
    } else if (panning_) {
        cam_.pan(mouseDelta_, viewportRect_[3]);
    } else if (wheel_ != 0) {
        cam_.dolly(wheel_);
    }
    mouseDelta_ = {}, wheel_ = 0;
    cam = cam_.camera(cam);
}

void EditorApp::frame(render::FrameOptions& fo, bool loading) {
    if (!imguiReady_) return;
    if (!loading && test_ && !test_->done() && test_->frame(*this)) { // the scenario's verdict ends the run
        for (const auto& f : test_->failures()) std::printf("editor-test: FAIL %s\n", f.c_str());
        std::printf("editor-test: %s %s\n", test_->name().c_str(), test_->passed() ? "PASSED" : "FAILED");
        std::fflush(stdout);
        host_->quit();
    }
    if (backend_ == Backend::Vulkan) ImGui_ImplVulkan_NewFrame();
    else if (backend_ == Backend::OpenGL) ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (loading) { // the World is mid-load: no panels reading it
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos({vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2}, ImGuiCond_Always, {0.5f, 0.5f});
        ImGui::Begin("##loading", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
        ImGui::TextUnformatted("Loading level...");
        ImGui::End();
    } else {
        drawUi();
    }
    ImGui::Render();
    drawData_ = ImGui::GetDrawData();
    if (backend_ == Backend::Vulkan && drawData_->Textures) // uploads submit to the queue: under the backend's lock, not mid-frame
        host_->renderer->withQueue([&] {
            for (ImTextureData* tex : *drawData_->Textures)
                if (tex->Status != ImTextureStatus_OK) ImGui_ImplVulkan_UpdateTexture(tex);
        });
    if (!loading) {
        ++frames_;
        fo.sceneRect = sceneRect_;
        fo.overlay = {}; // the status bar has it
        if (mode_ != Mode::Play) fo.ui = {}; // HUD and menus are the game's, in Play
        selectionLines(fo);
    }
    if (backend_ != Backend::None)
        fo.nativeUi = [this, b = backend_, dd = drawData_](void* cmd) { // per presented image (frame generation: twice)
            if (b == Backend::Vulkan) ImGui_ImplVulkan_RenderDrawData(dd, VkCommandBuffer(cmd));
            else ImGui_ImplOpenGL3_RenderDrawData(dd);
        };
}

// ---------------------------------------------------------------------------------------------------------------- modes

std::string EditorApp::play(Mode m) {
    if (mode_ != Mode::Edit) return mode_ == m ? "" : "already playing; stop first";
    try {
        snapshot_ = save::capture(*host_->world);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ou-editor: error: cannot snapshot the world for %s: %s\n", m == Mode::Play ? "Play" : "Simulate", e.what());
        return std::string("snapshot failed: ") + e.what();
    }
    markTicks_ = playTicks_ = host_->world->ticks();
    mode_ = m, paused_ = false, gameInput_ = m == Mode::Play && viewportHovered_;
    std::fprintf(stderr, "ou-editor: %s at tick %llu\n", m == Mode::Play ? "play" : "simulate", (unsigned long long)host_->world->ticks());
    return "";
}

void EditorApp::stop() {
    if (mode_ == Mode::Edit) return;
    std::fprintf(stderr, "ou-editor: stop at tick %llu, world restored\n", (unsigned long long)host_->world->ticks());
    if (snapshot_) host_->restore(*std::exchange(snapshot_, std::nullopt));
    mode_ = Mode::Edit, paused_ = false, gameInput_ = false;
}

void EditorApp::togglePause() {
    if (mode_ != Mode::Edit) paused_ = !paused_;
}

void EditorApp::openLevel(const std::string& unit, std::optional<game::Spawn> spawn) {
    stop(); // a running session ends first (its restore runs before the load)
    selection_ = -1, selectedUnit_.clear();
    host_->enterUnit(unit, spawn);
    std::fprintf(stderr, "ou-editor: open level %s\n", unit.c_str());
}

const script::Object* EditorApp::selectedObject() const {
    if (selection_ < 0) return nullptr;
    for (const auto& o : host_->world->script().objects())
        if (o.uid == selection_) return &o;
    return nullptr;
}

const EditorApp::IntroRow* EditorApp::selectedIntro() const {
    if (selection_ < 0) return nullptr;
    for (const auto& [unit, rows] : intros_)
        for (const auto& r : rows)
            if (r.uid == selection_) return &r;
    return nullptr;
}

std::optional<glm::vec3> EditorApp::selectionPosition() const {
    if (const script::Object* o = selectedObject()) return host_->world->objectOrigin(o->uid).value_or(o->pos);
    if (const IntroRow* r = selectedIntro()) return r->pos;
    return std::nullopt;
}

// The loaded units' intros (formats::parseUnit, which applies the unit override registry): the outliner's instances.
// Script objects exist only once the world ticked into a unit; intros are there from the load on. Re-read when the
// loaded set changes.
void EditorApp::refreshIntros() {
    std::string key = std::to_string(host_->world->levelLoads());
    for (const auto& u : host_->world->units()) key += " " + u.data.name;
    if (key == introsKey_) return;
    introsKey_ = key;
    std::map<std::string, std::vector<IntroRow>> next;
    for (const auto& u : host_->world->units()) {
        if (auto it = intros_.find(u.data.name); it != intros_.end() && it->second.size() && it->second.front().offset == u.offset) {
            next[u.data.name] = std::move(it->second); // still loaded where it was
            continue;
        }
        auto& rows = next[u.data.name];
        if (!u.data.drm) continue;
        try {
            for (const auto& in : formats::parseUnit(*u.data.drm).intros) {
                IntroRow r;
                r.uid = in.uniqueId, r.objectId = in.objectId, r.scriptId = in.scriptId, r.unit = u.data.name, r.offset = u.offset;
                const auto name = objectList_.find(in.objectId);
                r.name = in.objectId == 0xFFFA ? "marker" : name != objectList_.end() ? name->second : "object " + std::to_string(in.objectId);
                r.pos = glm::vec3(in.position[0], in.position[1], in.position[2]) + u.offset;
                r.rot = glm::vec3(in.rotation[0], in.rotation[1], in.rotation[2]);
                r.scale = (in.flags[1] & 0x10) ? glm::vec3(in.scale[0], in.scale[1], in.scale[2]) : glm::vec3(1);
                rows.push_back(std::move(r));
            }
        } catch (const std::exception& e) {
            std::fprintf(stderr, "ou-editor: warning: intros of %s: %s\n", u.data.name.c_str(), e.what());
        }
    }
    intros_ = std::move(next);
}

void EditorApp::focusSelection() {
    const auto at = selectionPosition();
    if (!at) return;
    cam_.lookAt(*at - cam_.forward() * 800.0f, *at);
}

void EditorApp::selectionLines(render::FrameOptions& fo) {
    const auto at = selectionPosition();
    if (!at) return;
    auto& lines = lines_[frames_ & 1]; // the GL backend caches line uploads by pointer and size: alternate buffers
    lines.assign(fo.debugLines.begin(), fo.debugLines.end());
    const glm::vec3 p = *at;
    constexpr float r = 150;
    const uint32_t colors[3] = {0xFF4040FFu, 0xFF40FF40u, 0xFFFF6040u}; // RGBA8 little-endian: red, green, blue axes
    for (int a = 0; a < 3; ++a) {
        glm::vec3 d(0);
        d[a] = r;
        lines.push_back({{p.x - d.x, p.y - d.y, p.z - d.z}, {p.x + d.x, p.y + d.y, p.z + d.z}, colors[a]});
    }
    fo.debugLines = lines;
}

// ---------------------------------------------------------------------------------------------------------- preferences

void EditorApp::loadPreferences() {
    std::ifstream in(prefsPath_);
    if (!in) return;
    try {
        const auto j = nlohmann::json::parse(in);
        for (size_t i = 0; i < kPanels; ++i) open_[i] = j.value("/panels"_json_pointer / kPanelNames[i], open_[i]);
        cam_.speed = std::clamp(j.value("cameraSpeed", cam_.speed), EditorCamera::kMinSpeed, EditorCamera::kMaxSpeed);
        timeScale_ = std::clamp(j.value("timeScale", timeScale_), 0.125, 4.0);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ou-editor: warning: %s: %s (defaults used)\n", prefsPath_.c_str(), e.what());
    }
}

void EditorApp::savePreferences() const {
    nlohmann::json j;
    for (size_t i = 0; i < kPanels; ++i) j["panels"][kPanelNames[i]] = open_[i];
    j["cameraSpeed"] = cam_.speed, j["timeScale"] = timeScale_;
    const std::string tmp = prefsPath_ + ".tmp";
    std::ofstream out(tmp, std::ios::trunc);
    out << j.dump(2) << "\n";
    out.close();
    std::error_code ec;
    if (out) std::filesystem::rename(tmp, prefsPath_, ec);
    if (!out || ec) std::fprintf(stderr, "ou-editor: warning: cannot write %s\n", prefsPath_.c_str());
}

// ------------------------------------------------------------------------------------------------------------ test host

std::optional<nlohmann::json> EditorApp::probe(const std::string& name) {
    const auto& w = *host_->world;
    if (name == "mode") return mode_ == Mode::Edit ? "edit" : mode_ == Mode::Play ? "play" : "simulate";
    if (name == "paused") return paused_;
    if (name == "unit") return w.currentUnit().data.name;
    if (name == "loadedUnits") return w.units().size();
    if (name == "selection") return selection_;
    if (name == "frames") return frames_;
    if (name == "ticks") return w.ticks();
    if (name == "ticks.sinceMark") return w.ticks() - markTicks_;
    if (name == "ticks.sincePlay") return int64_t(w.ticks()) - int64_t(playTicks_); // 0 after Stop: restored
    if (name == "sceneMeshes") return host_->scene->meshes.size();
    if (name == "camera.x") return cam_.position.x;
    if (name == "camera.y") return cam_.position.y;
    if (name == "camera.z") return cam_.position.z;
    if (name == "camera.yawDeg") return glm::degrees(cam_.yaw);
    if (name == "camera.speed") return cam_.speed;
    if (name == "viewport.width") return sceneRect_ ? sceneRect_->width : 0;
    if (name == "viewport.height") return sceneRect_ ? sceneRect_->height : 0;
    if (name.starts_with("panel."))
        for (size_t i = 0; i < kPanels; ++i)
            if (name.substr(6) == kPanelNames[i]) return open_[i];
    return std::nullopt;
}

std::string EditorApp::run(const nlohmann::json& s) {
    const std::string d = s["do"];
    if (d == "open-level") {
        std::optional<game::Spawn> sp;
        if (s.contains("spawn")) sp = game::Spawn{{s["spawn"][0].get<float>(), s["spawn"][1].get<float>(), s["spawn"][2].get<float>()},
                                                  glm::radians(s["spawn"][3].get<float>())};
        openLevel(s["unit"], sp);
    } else if (d == "set-camera") {
        const auto v = [&](const char* k) { return glm::vec3(s[k][0].get<float>(), s[k][1].get<float>(), s[k][2].get<float>()); };
        cam_.lookAt(v("position"), v("target"));
    } else if (d == "select-uid") {
        refreshIntros();
        selection_ = s["uid"].get<int32_t>();
        if (!selectionPosition()) return "no instance " + std::to_string(selection_) + " in the loaded units";
    } else if (d == "toggle-panel") {
        const std::string p = s["panel"];
        const auto it = std::ranges::find(kPanelNames, p);
        if (it == kPanelNames.end()) return "no panel " + p;
        bool& o = open_[size_t(it - kPanelNames.begin())];
        o = s.contains("open") ? s["open"].get<bool>() : !o;
    } else if (d == "play" || d == "simulate") {
        return play(d == "play" ? Mode::Play : Mode::Simulate);
    } else if (d == "pause") {
        if (mode_ == Mode::Edit) return "not playing";
        togglePause();
    } else if (d == "step") {
        if (mode_ == Mode::Edit || !paused_) return "step needs a paused session";
        stepPending_ = true;
    } else if (d == "stop") {
        if (mode_ == Mode::Edit) return "not playing";
        stop();
    } else if (d == "mark") {
        markTicks_ = host_->world->ticks();
    } else if (d == "mouse") { // real SDL events into the queue: the next frame's poll takes them through event()
        SDL_Event e{};
        const SDL_WindowID id = SDL_GetWindowID(host_->window);
        float mx = 0, my = 0;
        SDL_GetMouseState(&mx, &my);
        if (s.value("to", "") == "viewport") { // the viewport's centre (hovered from the next frame on)
            e.type = SDL_EVENT_MOUSE_MOTION, e.motion.windowID = id;
            e.motion.x = viewportRect_[0] + viewportRect_[2] / 2, e.motion.y = viewportRect_[1] + viewportRect_[3] / 2;
            e.motion.xrel = e.motion.x - mx, e.motion.yrel = e.motion.y - my;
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
    } else if (d == "screenshot") {
        host_->screenshot(s["path"].get<std::string>());
    }
    return "";
}

} // namespace ou::editor
