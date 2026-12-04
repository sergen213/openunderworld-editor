// Editor-test steps and probes for data integrity (EditorTest.hpp lists them): the modal prompt (unsaved changes,
// recovery) answered as its buttons do, a synthetic window close, an autosave, a hard crash (SIGKILL).
#include <algorithm>
#include <csignal>
#include <cstdio>

#include <SDL3/SDL_events.h>

#include "editor/EditorContext.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {

static std::optional<std::string> integrityStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    if (d == "prompt") { // presses the open prompt's button labelled "button", as ProjectUi's modal does
        if (!c.prompt) return std::string("no prompt is open");
        const auto& b = c.prompt->buttons;
        const auto it = std::ranges::find(b, s["button"].get<std::string>());
        if (it == b.end()) return "the prompt \"" + c.prompt->title + "\" has no button " + s["button"].dump();
        auto done = std::move(c.prompt->done);
        const std::string text = s.value("text", c.prompt->text);
        c.prompt.reset();
        if (done) done(c, size_t(it - b.begin()), text);
        return std::string();
    }
    if (d == "quit-event") { // the window manager's close: the engine loop takes it next frame (EditorHooks::closeRequested)
        SDL_Event e{};
        e.type = SDL_EVENT_QUIT;
        return SDL_PushEvent(&e) ? std::string() : std::string("SDL_PushEvent: ") + SDL_GetError();
    }
    if (d == "autosave") return c.project ? (c.autosave(), std::string()) : std::string("no project open");
    if (d == "crash") { // a hard kill: no shutdown hook, no autosave on exit (the recovery test's first run)
        std::fflush(nullptr);
        std::raise(SIGKILL);
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> integrityProbe(EditorContext& c, const std::string& name) {
    if (name == "prompt.title") return c.prompt ? nlohmann::json(c.prompt->title) : nlohmann::json();
    if (name == "prompt.buttons") return c.prompt ? nlohmann::json(c.prompt->buttons) : nlohmann::json();
    if (name == "close.requests") return c.closeRequests;
    if (name == "close.allowed") return c.closeAllowed;
    if (name == "project.recoverable") return c.project ? nlohmann::json(c.project->recoverable()) : nlohmann::json();
    return std::nullopt;
}

static std::string integrityCheck(const std::string& d, const nlohmann::json& s) {
    if (d == "prompt" && !s.value("button", std::string()).size()) return "prompt needs \"button\"";
    return "";
}

namespace {
const TestModuleRegistration kModule{{.name = "integrity",
                                      .order = 1010,
                                      .steps = {"prompt", "quit-event", "autosave", "crash"},
                                      .step = integrityStep,
                                      .probe = integrityProbe,
                                      .check = integrityCheck}};
} // namespace

} // namespace ou::editor
