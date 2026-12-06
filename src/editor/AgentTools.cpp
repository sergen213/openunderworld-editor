// The agent's tools (docs/agent.md): thin, permission-classified bindings of the editor's own command registry, test-step
// vocabulary and probes (EditorTest.hpp: every operation of the editor is one of them), plus screenshots, the log, the
// level list and confined project files. All run on the main thread between frames (agent::Bridge::pump).
#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>
#include <set>
#include <unistd.h>

#include <imgui.h>
#include <imgui_internal.h>

#include "agent/Image.hpp"
#include "agent/ProjectFs.hpp"
#include "editor/Agent.hpp"
#include "formats/Overrides.hpp"
#include "editor/EditorContext.hpp"
#include "editor/LevelTools.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

using agent::Call;
using agent::Class;
using agent::Classified;
using agent::Json;
using agent::ToolDef;
using agent::ToolResult;

bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }

Json schemaObject(Json properties, std::vector<std::string> required = {}) {
    Json s = {{"type", "object"}, {"properties", std::move(properties)}};
    if (!required.empty()) s["required"] = required;
    return s;
}

std::string keyName(const edit::Key& k) { return k.unit + "/" + k.local(); }

// One-line description of arguments for the question and the transcript.
std::string brief(const Json& j, size_t max = 140) {
    std::string s = j.dump(-1, ' ', false, Json::error_handler_t::replace);
    if (s.size() > max) s.resize(max), s += "...";
    return s;
}

Classified refused(std::string why) {
    Classified c;
    c.cls = Class::Read;
    c.refuse = std::move(why);
    return c;
}

// ---------------------------------------------------------------------------------------------------------- classes

const std::set<std::string> kForbiddenSteps = {
    "crash", "quit-event", // ends the process
    "key", "mouse",        // raw input would bypass every check here (Ctrl+S, clicking a prompt's button)
    "command",             // editor_run_command is the checked way
    "prompt",              // the user's own questions (unsaved changes, permissions) are theirs to answer
    "screenshot",          // viewport_screenshot
    "content-write",       // project_files
    "game-args",           // free-form arguments for the child ou-game process
    "agent-start", "agent-stop", "agent-turn", "agent-end-turn", "agent-mode", "agent-call", "agent-cancel", "agent-pause", // the bridge is not its own client
};
// They move what the user sees, never the project's data: allowed even in Read only mode.
const std::set<std::string> kViewSteps = {
    "wait-frames", "set-camera", "select-uid", "select-key", "clear-selection", "frame-all", "focus", "toggle-panel", "tool", "set-view",
    "click", "box", "mark", "view-mode", "show-overlays", "light-shapes", "water-shapes", "water-debug", "physics-overlays",
    "physics-query", "select-body", "select-light", "select-water", "select-material", "light-preview", "environment-preview",
    "content-browse", "content-select", "content-view", "content-inspect", "content-wait", "content-refresh", "content-thumbnail",
    "palette-wait", "palette-arm", "level-select", "level-preview", "measure", "bounds", "outliner-filter", "search", "layout",
    "validate-shader", "section-open", "runtime-select", "trace", "time-scale", "play", "simulate", "pause", "step", "restart",
    "anim-subject", "anim-clip", "anim-time", "anim-play", "anim-mark", "anim-set", "anim-edit-mode", "anim-edit-select", // what the Animation panel shows
    "game-stop", "game-focus", "game-wait",
    "open-level", "graphics", "revert-graphics", "brightness", "time-of-day", "selection-set", "clipboard-text", "copy", "autosave", "add-recent", "prune-recent",
};
const std::set<std::string> kDestructiveSteps = {"save-project", "save-project-as", "close-project", "new-project", "open-project", "revert-level",
                                                 "delete-unused-meshes", "content-delete", "level-import",
                                                 "share-install", "share-import", "share-active"}; // the user's installed-project list and active project

} // namespace

Class stepClass(const Json& s) {
    const std::string d = s.value("do", "");
    if (kForbiddenSteps.contains(d)) return Class::Forbidden;
    if (kDestructiveSteps.contains(d)) return Class::Destructive;
    if (d == "stop") return s.value("keep", false) ? Class::Mutate : Class::View; // Stop and Keep Simulation Changes edits the project
    if (d == "bookmark") return s.contains("recall") ? Class::View : Class::Mutate;
    if (d == "level-variant") return s.contains("remove") ? Class::Destructive : s.contains("load") ? Class::Mutate : Class::Mutate;
    if (d == "layout") return s.contains("delete") ? Class::Destructive : s.contains("save") ? Class::Mutate : Class::View;
    if (d == "tag" || d == "layer") return s.contains("select") ? Class::View : Class::Mutate;
    if (d == "selection-set") return s.contains("restore") ? Class::View : Class::Mutate;
    if (d == "mark") return Class::View;
    if (kViewSteps.contains(d)) return Class::View;
    return Class::Mutate;
}

Class commandClass(const std::string& id) {
    // The editor's own windows and the process: never the agent's.
    if (id == "file.show-folder") return Class::Forbidden; // opens the file manager
    static const char* const destructive[] = {"file.save", "file.close-project", "file.new-project", "file.open-project", "file.exit", "file.open-recent"};
    for (const char* d : destructive)
        if (startsWith(id, d)) return Class::Destructive; // file.save, file.save-all, file.save-as ...
    for (const char* w : {"delete-level", "delete-layout", "delete-unused", "revert", "discard", "remove-project"})
        if (id.find(w) != std::string::npos) return Class::Destructive;
    if (id == "play.stop-keep") return Class::Mutate;
    for (const char* v : {"view.", "play.", "window.", "tools.", "help.", "search."}) // window.save-layout writes only preferences
        if (startsWith(id, v)) return id == "window.save-layout" || (startsWith(id, "view.bookmark-store")) ? Class::Mutate : Class::View;
    for (const char* v : {"edit.clear-selection", "edit.focus-selection", "edit.copy", "file.start-screen", "file.project-settings", "file.open-level", "agent."})
        if (startsWith(id, v)) return startsWith(id, "agent.") ? Class::Forbidden : Class::View;
    return Class::Mutate;
}

std::string probeProblem(const std::string& n) {
    // Probes that read a file name it themselves: only through project_files (confined).
    for (const char* p : {"content.ppm|", "image.mean:", "image.diff:", "ui.mean:"})
        if (startsWith(n, p)) return "this probe reads a file by path: use viewport_screenshot / project_files";
    if (startsWith(n, "levelfile:")) {
        const std::string rest = n.substr(10);
        const std::string path = rest.substr(0, rest.find(':'));
        if (auto why = agent::ProjectFs::lexicalProblem(path); !why.empty()) return why;
        if (auto why = agent::ProjectFs::readProtected(path); !why.empty()) return why;
    }
    if (startsWith(n, "prefs:") && (n.find("/agent") != std::string::npos || n.find("secret") != std::string::npos || n.find("token") != std::string::npos || n.find("key") != std::string::npos))
        return "that preference is not readable by the agent";
    return "";
}

namespace {

// ---------------------------------------------------------------------------------------------------- step execution

// Waits for what a step starts: its own frames, a level load, a reload. `deadline`: wall clock.
struct StepState {
    bool started = false;
    int settle = 2;
    std::chrono::steady_clock::time_point deadline;
    size_t histPos = 0, histSize = 0;
    uint64_t rev = 0; // EditorContext::historyRevision when the call began
    std::string undoBefore;
    int remaining = 0; // play_step: ticks still to run
    std::string error;
};

Json selectionJson(EditorContext& c) {
    Json a = Json::array();
    for (const auto& k : c.selection.keys()) a.push_back(keyName(k));
    return a;
}

Json historyJson(EditorContext& c, const StepState& st) {
    Json h = {{"position", c.history.position()}, {"size", c.history.size()}};
    if (c.history.canUndo()) h["undo"] = c.history.undoLabel();
    if (st.rev != c.historyRevision) h["changed"] = true;
    return h;
}

Json stateLite(EditorContext& c, const StepState& st, AgentServices& a) {
    a.settleHistory(); // the turn's entry exists before the result tells the history
    Json j = {{"mode", c.mode == Mode::Edit ? "edit" : c.mode == Mode::Play ? "play" : "simulate"},
              {"unit", c.host->world->currentUnit().data.name},
              {"selection", selectionJson(c)},
              {"history", historyJson(c, st)},
              {"dirty", c.dirty()}};
    if (c.prompt) j["prompt"] = c.prompt->title; // a question for the user is open; the agent cannot answer it
    return j;
}

// Runs `step` on its first frame, then waits until the editor settled. `pending` until then.
ToolResult runStep(AgentServices& a, Call& call, const Json& step, int settleFrames) {
    auto& st = call.state;
    EditorContext& c = a.ctx;
    if (!st.has_value()) st = StepState{};
    StepState& s = std::any_cast<StepState&>(st);
    if (!s.started) {
        s.started = true, s.settle = settleFrames, s.histPos = c.history.position(), s.histSize = c.history.size(), s.rev = c.historyRevision;
        s.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
        try {
            (void)EditorTest::parse({{"version", 1}, {"steps", Json::array({step})}});
        } catch (const std::exception& e) {
            return ToolResult::error(std::string("bad step: ") + e.what());
        }
        std::string error;
        try {
            error = a.host.run(step);
        } catch (const std::exception& e) {
            error = std::string("step failed: ") + e.what();
        }
        if (!error.empty()) return ToolResult::error(error + (s.rev != c.historyRevision ? " (part of it was applied: see the history)" : ""));
        if (step.value("do", "") == "wait-frames") s.settle = std::clamp(step.value("frames", 1), 0, 600);
        return ToolResult::wait();
    }
    if (c.levelLoading() || int(call.frames) < s.settle) {
        if (std::chrono::steady_clock::now() < s.deadline) return ToolResult::wait();
        return ToolResult::error("the editor did not settle within 90 s (a level load that does not finish?)");
    }
    const Json state = stateLite(c, s, a);
    std::string undo = state["history"].value("undo", "");
    return ToolResult::ok(state.dump(), "ok" + (s.rev != c.historyRevision ? " (history: " + undo + ")" : std::string()));
}

// ------------------------------------------------------------------------------------------------------------ tools

ToolDef describeState(AgentServices& a) {
    ToolDef t;
    t.name = "editor_describe_state";
    t.description = "The editor's state in one answer: mode (edit / play / simulate), the loaded level, the open project (name, folder, unsaved changes), "
                    "selection, camera, undo history, open panels, renderer, loading state. Call it first and after anything that may have changed the world.";
    t.readOnlyHint = true;
    t.classify = [](const Json&) { Classified c; c.cls = Class::Read; c.describe = ""; return c; };
    t.run = [&a](Call&) {
        EditorContext& c = a.ctx;
        c.refreshInstances();
        Json j;
        j["mode"] = c.mode == Mode::Edit ? "edit" : c.mode == Mode::Play ? "play" : "simulate";
        j["paused"] = c.paused, j["timeScale"] = c.timeScale, j["levelLoading"] = c.levelLoading();
        j["unit"] = c.host->world->currentUnit().data.name;
        Json loaded = Json::array();
        for (const auto& u : c.host->world->units()) loaded.push_back(u.data.name);
        j["loadedUnits"] = loaded;
        j["renderer"] = c.host->rendererName;
        if (c.project) j["project"] = {{"open", true}, {"name", c.project->name()}, {"dir", c.project->dir().string()}, {"dirty", c.dirty()}};
        else j["project"] = {{"open", false}, {"note", "edits need a project: the user opens or creates one (File > New Project)"}};
        Json sel = Json::array();
        for (const auto& k : c.selection.keys()) {
            Json e = {{"key", keyName(k)}};
            if (const edit::Instance* in = c.instances.find(k)) {
                e["name"] = in->name, e["objectId"] = in->objectId;
                e["position"] = {in->world[3].x, in->world[3].y, in->world[3].z};
            }
            sel.push_back(e);
        }
        j["selection"] = sel;
        j["camera"] = {{"position", {c.camera.position.x, c.camera.position.y, c.camera.position.z}}, {"yawDeg", glm::degrees(c.camera.yaw)}, {"pitchDeg", glm::degrees(c.camera.pitch)}};
        j["history"] = {{"position", c.history.position()}, {"size", c.history.size()}, {"undo", c.history.canUndo() ? c.history.undoLabel() : ""}, {"redo", c.history.canRedo() ? c.history.redoLabel() : ""}};
        j["instances"] = c.instances.all().size();
        Json panels = Json::array();
        for (const auto& p : c.panels)
            if (p->visible) panels.push_back(p->id());
        j["openPanels"] = panels;
        j["viewport"] = {{"width", c.sceneRect ? c.sceneRect->width : 0}, {"height", c.sceneRect ? c.sceneRect->height : 0}};
        j["agent"] = {{"mode", agent::modeName(a.bridge.mode())}, {"turn", a.bridge.turnLabel()}, {"callsThisTurn", a.bridge.turnCalls()}, {"changesThisTurn", a.bridge.turnMutations()},
                      {"maxCallsPerTurn", a.bridge.limits.maxCallsPerTurn}};
        if (c.prompt) j["prompt"] = c.prompt->title;
        return ToolResult::ok(j.dump(2), "state");
    };
    return t;
}

ToolDef listCommands(AgentServices& a) {
    ToolDef t;
    t.name = "editor_list_commands";
    t.description = "The editor's registered commands (every menu item and shortcut): id, label, category, whether it can run now (else why not), and whether the agent needs to ask first (class).";
    t.inputSchema = schemaObject({{"filter", {{"type", "string"}, {"description", "words that must all appear in 'category: label' or the id"}}}});
    t.readOnlyHint = true;
    t.classify = [](const Json&) { Classified c; c.cls = Class::Read; return c; };
    t.run = [&a](Call& call) {
        const std::string filter = call.args.value("filter", "");
        std::string out;
        int n = 0;
        for (const auto& cmd : a.ctx.commands.all()) {
            if (!filter.empty() && !CommandRegistry::matches(cmd, filter) && cmd.id.find(filter) == std::string::npos) continue;
            const auto cls = commandClass(cmd.id);
            if (cls == Class::Forbidden) continue;
            const std::string why = a.ctx.commands.blocked(cmd.id, a.ctx);
            out += cmd.id + " | " + CommandRegistry::labelNow(cmd, a.ctx) + " | " + agent::className(cls) + (why.empty() ? "" : " | blocked: " + why) + "\n";
            ++n;
        }
        return ToolResult::ok(out.empty() ? "no command matches" : out, std::to_string(n) + " commands");
    };
    return t;
}

ToolDef runCommand(AgentServices& a) {
    ToolDef t;
    t.name = "editor_run_command";
    t.description = "Runs one editor command by id, exactly as its menu item does (editor_list_commands lists them). Waits until the editor settled. "
                    "Saving, closing / opening a project and similar need the user's permission.";
    t.inputSchema = schemaObject({{"id", {{"type", "string"}}}}, {"id"});
    t.classify = [&a](const Json& args) {
        Classified c;
        if (!args.contains("id") || !args["id"].is_string()) return refused("editor_run_command needs an id");
        const std::string id = args["id"];
        if (!a.ctx.commands.find(id)) return refused("no command " + id + " (editor_list_commands)");
        c.cls = commandClass(id), c.describe = "command " + id, c.grantKey = "editor_run_command:" + id;
        return c;
    };
    t.run = [&a](Call& call) -> ToolResult {
        if (!call.state.has_value()) call.state = StepState{};
        StepState& s = std::any_cast<StepState&>(call.state);
        EditorContext& c = a.ctx;
        if (!s.started) {
            s.started = true, s.histPos = c.history.position(), s.histSize = c.history.size(), s.rev = c.historyRevision;
            s.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
            const std::string why = c.commands.execute(call.args["id"], c);
            if (!why.empty()) return ToolResult::error("the command cannot run now: " + why);
            return ToolResult::wait();
        }
        if (c.levelLoading() || call.frames < 2) return std::chrono::steady_clock::now() < s.deadline ? ToolResult::wait() : ToolResult::error("the editor did not settle within 90 s");
        return ToolResult::ok(stateLite(c, s, a).dump(), "ok");
    };
    return t;
}

ToolDef editorStep(AgentServices& a) {
    ToolDef t;
    t.name = "editor_step";
    t.description = "Runs one editor step live: the editor's scripted-test vocabulary (editor_help lists every step and probe), e.g. "
                    "{\"do\":\"select-key\",\"key\":\"l2_cliffclimb/intro:3831\"}, {\"do\":\"set-transform\",\"offset\":[0,0,100]}, {\"do\":\"create\",\"objectId\":12,\"position\":[x,y,z]}, "
                    "{\"do\":\"set-property\",\"field\":\"objectId\",\"value\":12}. Returns when the editor settled (level loads included). Raw key / mouse "
                    "input, quitting, and the user's prompts are not available. Changes need a project and join this turn's single undo entry.";
    t.inputSchema = schemaObject({{"step", {{"type", "object"}, {"description", "{\"do\": \"<step>\", ...its arguments}"}}},
                                  {"settleFrames", {{"type", "integer"}, {"description", "editor frames to wait after the step (default 2)"}}}},
                                 {"step"});
    t.classify = [](const Json& args) {
        Classified c;
        if (!args.contains("step") || !args["step"].is_object() || !args["step"].contains("do") || !args["step"]["do"].is_string()) return refused("editor_step needs {\"step\": {\"do\": ...}}");
        const Json& s = args["step"];
        c.cls = stepClass(s);
        const std::string d = s["do"];
        c.describe = "step " + brief(s), c.grantKey = "editor_step:" + d;
        if (c.cls == Class::Forbidden) return refused("the step '" + d + "' is not available to the agent" + (d == "command" ? " (use editor_run_command)" : d == "screenshot" ? " (use viewport_screenshot)" : ""));
        // Steps that name a file: inside the project only (they read or write it); the project lifecycle steps ask.
        if (d == "share-import" && s.contains("dest")) return refused("share-import: 'dest' is not available to the agent (it imports into the project list)");
        for (const char* key : {"file", "path", "dir"}) {
            if (!s.contains(key)) continue;
            if (!s[key].is_string()) return refused(std::string(key) + " must be a string");
            const bool lifecycle = d == "new-project" || d == "open-project" || d == "save-project-as" || d == "add-recent";
            if (lifecycle) continue;
            if (auto why = agent::ProjectFs::lexicalProblem(s[key].get<std::string>()); !why.empty()) return refused(std::string(key) + ": " + why + " (paths are relative to the project folder)");
        }
        return c;
    };
    t.run = [&a](Call& call) -> ToolResult {
        Json step = call.args["step"];
        const std::string d = step["do"];
        if (step.contains("file") || step.contains("path") || step.contains("dir")) { // project-relative -> absolute, links refused
            const bool lifecycle = d == "new-project" || d == "open-project" || d == "save-project-as" || d == "add-recent";
            if (!lifecycle) {
                if (!a.ctx.project) return ToolResult::error("no project is open");
                const agent::ProjectFs fs(a.ctx.project->dir());
                for (const char* key : {"file", "path", "dir"})
                    if (step.contains(key)) {
                        std::filesystem::path abs;
                        if (auto why = fs.checkedPath(step[key].get<std::string>(), abs); !why.empty()) return ToolResult::error(std::string(key) + ": " + why);
                        step[key] = abs.string();
                    }
            }
        }
        return runStep(a, call, step, std::clamp(call.args.value("settleFrames", 2), 0, 600));
    };
    return t;
}

ToolDef editorHelp() {
    ToolDef t;
    t.name = "editor_help";
    t.description = "The step and probe vocabulary of editor_step / editor_probe (the editor's scripted-test format): every step with its arguments, every probe name. Also lists what the agent cannot do.";
    t.readOnlyHint = true;
    t.classify = [](const Json&) { Classified c; c.cls = Class::Read; return c; };
    t.run = [](Call&) {
        std::string text = "Use these as editor_step {\"step\": {\"do\": ...}} and editor_probe {\"names\": [...]}. Lines starting 'Probes:' list probe names. 'expect' steps are not needed: read probes instead.\n"
                           "NOT available to the agent: command (use editor_run_command), key, mouse, screenshot (use viewport_screenshot), content-write (use project_files), prompt, quit-event, crash. "
                           "Paths in steps are relative to the project folder.\n\n";
        text += kStepVocabulary;
        return ToolResult::ok(text, "vocabulary");
    };
    return t;
}

ToolDef probeTool(AgentServices& a) {
    ToolDef t;
    t.name = "editor_probe";
    t.description = "Reads editor / engine values by probe name (editor_help lists them): e.g. selection.count, instances.count, camera.x, world.object.<uid>.x, project.dirty, history.size, level.<unit>.records. Returns {name: value}; an unknown name gives null.";
    t.inputSchema = schemaObject({{"names", {{"type", "array"}, {"items", {{"type", "string"}}}, {"description", "up to 64 probe names"}}}}, {"names"});
    t.readOnlyHint = true;
    t.classify = [](const Json& args) {
        Classified c;
        c.cls = Class::Read;
        if (!args.contains("names") || !args["names"].is_array() || args["names"].empty() || args["names"].size() > 64) return refused("editor_probe needs 1..64 names");
        c.describe = brief(args["names"]);
        for (const auto& n : args["names"]) {
            if (!n.is_string()) return refused("names are strings");
            if (auto why = probeProblem(n.get<std::string>()); !why.empty()) return refused(n.get<std::string>() + ": " + why);
        }
        return c;
    };
    t.run = [&a](Call& call) {
        Json out = Json::object();
        for (const auto& n : call.args["names"]) {
            try {
                const auto v = a.host.probe(n.get<std::string>());
                out[n.get<std::string>()] = v ? *v : Json();
            } catch (const std::exception& e) {
                out[n.get<std::string>()] = std::string("error: ") + e.what();
            }
        }
        return ToolResult::ok(out.dump(2), "probes");
    };
    return t;
}

// ----------------------------------------------------------------------------------------------------- screenshot

} // namespace

std::string AgentServices::startShot(Shot& s, const std::string& panel, int maxWidth) {
    s.panel = panel, s.maxWidth = std::clamp(maxWidth, 128, 2048), s.frames = 0;
    if (panel != "Viewport" && panel != "window") {
        const Panel* p = ctx.panel(panel);
        if (!p) return "no panel " + panel;
        if (!p->visible) return "the panel " + panel + " is closed (editor_step toggle-panel to open it)";
    }
    const auto dir = active() ? std::filesystem::path(session().socketPath).parent_path() : std::filesystem::temp_directory_path();
    static uint64_t counter = 0;
    s.file = dir / ("shot-" + std::to_string(::getpid()) + "-" + std::to_string(++counter) + ".ppm");
    std::error_code ec;
    std::filesystem::remove(s.file, ec);
    ctx.host->screenshot(s.file);
    return "";
}

bool AgentServices::pollShot(Shot& s, ShotResult& out) {
    EditorContext& c = ctx;
    ++s.frames;
    std::ifstream f(s.file, std::ios::binary);
    agent::Rgb img;
    if (f) {
        const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (!agent::parsePpm(bytes, img).empty()) img = {}; // still being written
    }
    if (img.w == 0) {
        if (s.frames < 600) return false;
        out.error = "the screenshot was not written";
        return true;
    }
    std::error_code ec;
    std::filesystem::remove(s.file, ec);
    const float scale = ImGui::GetIO().DisplaySize.x > 0 ? float(img.w) / ImGui::GetIO().DisplaySize.x : 1.0f;
    std::array<int, 4> rect{0, 0, img.w, img.h};
    if (s.panel == "Viewport" && c.sceneRect) rect = {int(c.sceneRect->x), int(c.sceneRect->y), int(c.sceneRect->width), int(c.sceneRect->height)};
    else if (s.panel != "window")
        if (const ImGuiWindow* w = ImGui::FindWindowByName(s.panel.c_str()))
            rect = {int(w->Pos.x * scale), int(w->Pos.y * scale), int(w->Size.x * scale), int(w->Size.y * scale)};
    const agent::Rgb part = agent::fit(agent::crop(img, rect), s.maxWidth);
    out.png = agent::encodePng(part);
    if (out.png.empty()) {
        out.error = "the PNG could not be made";
        return true;
    }
    out.w = part.w, out.h = part.h, out.flat = agent::litPixels(part) == 0;
    out.label = s.panel + " " + std::to_string(part.w) + "x" + std::to_string(part.h) + (out.flat ? " (flat colour: nothing rendered here yet?)" : "") + " | mode " +
                (c.mode == Mode::Edit ? "edit" : c.mode == Mode::Play ? "play" : "simulate") + " | level " + c.host->world->currentUnit().data.name;
    return true;
}

namespace {

ToolDef screenshotTool(AgentServices& a) {
    ToolDef t;
    t.name = "viewport_screenshot";
    t.description = "A PNG of what the user sees: the viewport by default, or one panel ('Outliner', 'Details', 'Log', ...) or the whole 'window'. "
                    "LOOK at it after every change before you say it worked. Taken from the next drawn frame.";
    t.inputSchema = schemaObject({{"panel", {{"type", "string"}, {"description", "'Viewport' (default), 'window', or a panel name"}}},
                                  {"maxWidth", {{"type", "integer"}, {"description", "downscale to at most this many pixels wide (default 1024, 256..2048)"}}}});
    t.readOnlyHint = true;
    t.classify = [](const Json& args) { Classified c; c.cls = Class::Read; c.describe = args.value("panel", "Viewport"); return c; };
    t.run = [&a](Call& call) -> ToolResult {
        if (!call.state.has_value()) {
            AgentServices::Shot s;
            if (auto why = a.startShot(s, call.args.value("panel", "Viewport"), std::clamp(call.args.value("maxWidth", 1024), 256, 2048)); !why.empty()) return ToolResult::error(why);
            call.state = std::move(s);
            return ToolResult::wait();
        }
        AgentServices::ShotResult r;
        if (!a.pollShot(std::any_cast<AgentServices::Shot&>(call.state), r)) return ToolResult::wait();
        if (!r.error.empty()) return ToolResult::error(r.error);
        ToolResult out;
        out.content.push_back({agent::Content::Kind::Text, r.label, {}, {}});
        out.content.push_back({agent::Content::Kind::Image, {}, agent::base64(r.png), "image/png"});
        out.summary = std::to_string(r.w) + "x" + std::to_string(r.h);
        return out;
    };
    return t;
}

// ---------------------------------------------------------------------------------------------------------------- log

ToolDef logTool(AgentServices& a) {
    ToolDef t;
    t.name = "log_tail";
    t.description = "The last lines of the editor Log (the engine's and editor's own messages, including the agent's own calls) or the Console panel's output.";
    t.inputSchema = schemaObject({{"lines", {{"type", "integer"}, {"description", "default 40, at most 400"}}},
                                  {"minSeverity", {{"type", "string"}, {"enum", Json::array({"info", "warning", "error"})}}},
                                  {"contains", {{"type", "string"}, {"description", "only lines with this text"}}},
                                  {"source", {{"type", "string"}, {"enum", Json::array({"log", "console"})}}}});
    t.readOnlyHint = true;
    t.classify = [](const Json&) { Classified c; c.cls = Class::Read; return c; };
    t.run = [&a](Call& call) {
        const size_t want = size_t(std::clamp(call.args.value("lines", 40), 1, 400));
        const std::string contains = call.args.value("contains", ""), sev = call.args.value("minSeverity", "info");
        const Severity min = sev == "error" ? Severity::Error : sev == "warning" ? Severity::Warning : Severity::Info;
        std::vector<std::string> lines;
        if (call.args.value("source", "log") == "console") {
            for (const auto& l : a.ctx.console.lines()) lines.push_back(l.text);
        } else {
            if (!a.ctx.log) return ToolResult::error("the log is not captured in this run");
            std::vector<LogLine> tmp;
            const size_t total = a.ctx.log->fetch(SIZE_MAX, tmp);
            tmp.clear();
            a.ctx.log->fetch(total > 4000 ? total - 4000 : 0, tmp);
            for (const auto& l : tmp)
                if (l.severity >= min) lines.push_back(l.text);
        }
        std::erase_if(lines, [&](const std::string& l) { return !contains.empty() && l.find(contains) == std::string::npos; });
        if (lines.size() > want) lines.erase(lines.begin(), lines.end() - long(want));
        std::string out;
        for (const auto& l : lines) out += l + "\n";
        return ToolResult::ok(out.empty() ? "(no matching lines)" : out, std::to_string(lines.size()) + " lines");
    };
    return t;
}

// -------------------------------------------------------------------------------------------------------------- levels

ToolDef listLevels(AgentServices& a) {
    ToolDef t;
    t.name = "list_levels";
    t.description = "The game's levels (units): name, chapter, how many placed things, lights and neighbouring levels. The first call may wait for the level scan.";
    t.readOnlyHint = true;
    t.classify = [](const Json&) { Classified c; c.cls = Class::Read; return c; };
    t.run = [&a](Call& call) -> ToolResult {
        LevelServices& L = level(a.ctx, true);
        L.palette.poll();
        if (!L.palette.ready()) return call.frames < 3600 ? ToolResult::wait() : ToolResult::error("the level scan did not finish");
        std::string out = "current: " + a.ctx.host->world->currentUnit().data.name + "\n";
        for (const auto& u : L.palette.unitInfos()) {
            out += u.name + " | chapter " + std::to_string(u.chapter) + " | intros " + std::to_string(u.intros) + " | lights " + std::to_string(u.lights) + " | to:";
            for (const auto& n : u.neighbours) out += " " + n;
            out += "\n";
        }
        return ToolResult::ok(out, std::to_string(L.palette.unitInfos().size()) + " levels");
    };
    return t;
}

ToolDef openLevel(AgentServices& a) {
    ToolDef t;
    t.name = "open_level";
    t.description = "Loads a level (unit name from list_levels) into the editor, optionally with Lara's spawn [x, y, z, yawDeg] (unit frame). Waits for the load. The project's changes stay in its documents.";
    t.inputSchema = schemaObject({{"unit", {{"type", "string"}}}, {"spawn", {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 4}, {"maxItems", 4}}}}, {"unit"});
    t.classify = [](const Json& args) {
        Classified c;
        if (!args.contains("unit") || !args["unit"].is_string()) return refused("open_level needs a unit");
        c.cls = Class::View, c.describe = "open level " + args["unit"].get<std::string>();
        return c;
    };
    t.run = [&a](Call& call) {
        Json step = {{"do", "open-level"}, {"unit", call.args["unit"]}};
        if (call.args.contains("spawn")) step["spawn"] = call.args["spawn"];
        return runStep(a, call, step, 3);
    };
    return t;
}

// ------------------------------------------------------------------------------------------------------ project files

ToolDef projectFiles(AgentServices& a) {
    ToolDef t;
    t.name = "project_files";
    t.description = "Files of the OPEN PROJECT folder only (never the game folder, never outside the project): action 'list' a folder, 'read' a text file, 'write' a text file (creating folders). "
                    "Paths are relative to the project folder. The project's own documents (project.json, levels/) are changed with editor steps, not written here.";
    t.inputSchema = schemaObject({{"action", {{"type", "string"}, {"enum", Json::array({"list", "read", "write"})}}},
                                  {"path", {{"type", "string"}, {"description", "relative; '' lists the project folder"}}},
                                  {"text", {{"type", "string"}, {"description", "write: the file's content (at most 1 MiB)"}}},
                                  {"overwrite", {{"type", "boolean"}, {"description", "write: replace an existing file (asks the user)"}}}},
                                 {"action"});
    t.classify = [&a](const Json& args) {
        Classified c;
        const std::string act = args.value("action", "");
        const std::string path = args.value("path", "");
        if (act != "list" && act != "read" && act != "write") return refused("action is list, read or write");
        if (!a.ctx.project) return refused("no project is open");
        if (auto why = agent::ProjectFs::lexicalProblem(path); !why.empty()) return refused(why);
        c.describe = act + " " + (path.empty() ? "." : path);
        if (act != "write") return c.cls = Class::Read, c;
        if (auto why = agent::ProjectFs::writeProtected(path); !why.empty()) return refused(why);
        if (!args.contains("text") || !args["text"].is_string()) return refused("write needs text");
        const bool exists = agent::ProjectFs(a.ctx.project->dir()).exists(path);
        if (exists && !args.value("overwrite", false)) return refused("'" + path + "' exists: pass overwrite true to replace it (the user is asked)");
        c.cls = exists ? Class::Destructive : Class::Mutate;
        c.grantKey = "project_files:" + path;
        c.describe += " (" + std::to_string(args["text"].get<std::string>().size()) + " bytes" + (exists ? ", replaces the file" : "") + ")";
        return c;
    };
    t.run = [&a](Call& call) -> ToolResult {
        if (!a.ctx.project) return ToolResult::error("no project is open");
        const agent::ProjectFs fs(a.ctx.project->dir());
        const std::string act = call.args["action"], path = call.args.value("path", "");
        if (act == "list") {
            const auto l = fs.list(path);
            if (!l.error.empty()) return ToolResult::error(l.error);
            std::string out;
            for (const auto& e : l.entries) out += (e.dir ? "dir  " : "file ") + e.name + (e.dir ? "/" : " " + std::to_string(e.size) + " bytes") + "\n";
            return ToolResult::ok(out.empty() ? "(empty)" : out, std::to_string(l.entries.size()) + " entries");
        }
        if (act == "read") {
            const auto r = fs.read(path);
            if (!r.error.empty()) return ToolResult::error(r.error);
            return ToolResult::ok(r.text + (r.truncated ? "\n[cut: the file has " + std::to_string(r.size) + " bytes]" : ""), std::to_string(r.size) + " bytes");
        }
        if (const std::string why = fs.write(path, call.args["text"], call.args.value("overwrite", false)); !why.empty()) return ToolResult::error(why);
        (void)a.host.run({{"do", "content-refresh"}}); // the Content Browser lists the project's files again
        return ToolResult::ok("written " + path, "wrote " + path);
    };
    return t;
}

// -------------------------------------------------------------------------------------------------- undo and Play

ToolDef undoRedo(AgentServices& a, bool undo) {
    ToolDef t;
    t.name = undo ? "editor_undo" : "editor_redo";
    t.description = undo ? "Undo the last history entry (this turn's agent changes are ONE entry). The same as Ctrl+Z."
                         : "Redo the last undone history entry. The same as Ctrl+Y.";
    t.inputSchema = schemaObject({{"count", {{"type", "integer"}, {"description", "how many entries (default 1, at most 20)"}}}});
    t.classify = [undo](const Json& args) {
        Classified c;
        c.cls = Class::Mutate, c.describe = std::string(undo ? "undo" : "redo") + " x" + std::to_string(args.value("count", 1));
        return c;
    };
    t.run = [&a, undo](Call& call) -> ToolResult {
        EditorContext& c = a.ctx;
        const int n = std::clamp(call.args.value("count", 1), 1, 20);
        std::string done;
        for (int i = 0; i < n; ++i) {
            const std::string label = undo ? c.history.undoLabel() : c.history.redoLabel();
            const std::string why = c.commands.execute(undo ? "edit.undo" : "edit.redo", c);
            if (!why.empty()) return done.empty() ? ToolResult::error("nothing to " + std::string(undo ? "undo" : "redo") + ": " + why) : ToolResult::ok(done);
            done += (undo ? "undid " : "redid ") + label + "\n";
        }
        return ToolResult::ok(done, done.substr(0, done.find('\n')));
    };
    return t;
}

// ------------------------------------------------------------------------------------------------------------ finding things

std::string lower(std::string s) {
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

std::optional<edit::Key> keyFromName(const std::string& s) { // "unit/intro:123"
    const size_t slash = s.find('/');
    if (slash == std::string::npos) return std::nullopt;
    return edit::Key::parseLocal(s.substr(0, slash), std::string_view(s).substr(slash + 1));
}

Json vec(const glm::vec3& v) { return Json::array({v.x, v.y, v.z}); }

// An instance as the lists show it.
Json instanceBrief(EditorContext& c, const edit::Instance& in) {
    const Json m = c.meta(in.key);
    Json j = {{"key", keyName(in.key)}, {"objectId", in.objectId}, {"name", in.name}, {"category", edit::categoryName(in.category)},
              {"position", vec(glm::vec3(in.world[3]))}, {"unitPosition", vec(glm::vec3(in.local[3]))}, {"selected", c.selection.contains(in.key)}};
    if (!in.typeName.empty() && in.typeName != in.name) j["type"] = in.typeName;
    if (m.contains("label") && m["label"].is_string()) j["label"] = m["label"];
    if (m.contains("layer") && m["layer"].is_string() && !m["layer"].get<std::string>().empty()) j["layer"] = m["layer"];
    if (m.contains("tags") && m["tags"].is_array() && !m["tags"].empty()) j["tags"] = m["tags"];
    if (in.dormant) j["dormant"] = true;
    if (in.hidden) j["hidden"] = true;
    return j;
}

ToolDef listInstances(AgentServices& a) {
    ToolDef t;
    t.name = "editor_list_instances";
    t.description = "Finds objects in the loaded level(s): props, triggers, enemies, lights, water, pickups, doors, checkpoints... Filters (all optional, combined): "
                    "unit, text (substring of the object name / type / label, case-insensitive), objectId, category (Prop, Marker, Scripted, Trigger, Door, Switch, Enemy, Pickup, "
                    "Breakable, Checkpoint, Grapple, Vehicle, Water, Cinematic, PlayerStart, Imf, Light, Portal), selected (true = only the selection), layer, tag, "
                    "near {point: [x,y,z] in world coordinates | \"camera\" | \"selection\", radius} (sorted nearest first, each item then has distance). "
                    "Returns {total, offset, items} with key (unit/kind:id, what select-key takes), objectId, name, category, position (world), unitPosition, selected, "
                    "label / layer / tags. At most 200 per call: page with offset. Select one with editor_step {do: select-key, key}.";
    t.inputSchema = schemaObject({{"unit", {{"type", "string"}}},
                                  {"text", {{"type", "string"}}},
                                  {"objectId", {{"type", "integer"}}},
                                  {"category", {{"type", "string"}}},
                                  {"selected", {{"type", "boolean"}}},
                                  {"layer", {{"type", "string"}}},
                                  {"tag", {{"type", "string"}}},
                                  {"near", {{"type", "object"}, {"properties", {{"point", {}}, {"radius", {{"type", "number"}}}}}}},
                                  {"offset", {{"type", "integer"}, {"minimum", 0}}},
                                  {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", 200}}}});
    t.readOnlyHint = true;
    t.classify = [](const Json& g) {
        if (g.contains("near") && !g["near"].is_object()) return refused("near must be {point, radius}");
        if (g.contains("near") && g["near"].contains("point")) {
            const Json& p = g["near"]["point"];
            const bool named = p.is_string() && (p == "camera" || p == "selection");
            const bool xyz = p.is_array() && p.size() == 3 && std::all_of(p.begin(), p.end(), [](const Json& x) { return x.is_number(); });
            if (!named && !xyz) return refused("near.point must be [x,y,z], \"camera\" or \"selection\"");
        }
        Classified c;
        c.cls = Class::Read;
        return c;
    };
    t.run = [&a](Call& call) {
        EditorContext& c = a.ctx;
        c.refreshInstances();
        const Json& g = call.args;
        const std::string unit = g.value("unit", ""), text = lower(g.value("text", "")), cat = lower(g.value("category", "")), layer = g.value("layer", ""), tag = g.value("tag", "");
        const bool hasId = g.contains("objectId");
        const int64_t oid = g.value("objectId", int64_t(0));
        const bool onlySel = g.contains("selected");
        const bool selWanted = g.value("selected", false);
        bool near = false;
        glm::vec3 origin{0};
        float radius = 1e30f;
        if (g.contains("near")) {
            const Json& n = g["near"];
            const Json p = n.contains("point") ? n["point"] : Json("camera");
            if (p.is_array()) origin = {p[0].get<float>(), p[1].get<float>(), p[2].get<float>()}, near = true;
            else if (p == "camera") origin = c.camera.position, near = true;
            else if (const edit::Instance* s = c.primaryInstance()) origin = glm::vec3(s->world[3]), near = true;
            else return ToolResult::error("near.point \"selection\": nothing is selected");
            radius = n.value("radius", 1e30f);
        }
        if (!cat.empty()) { // a typo is an answer, not an empty list
            bool known = false;
            for (const auto& in : c.instances.all()) known |= lower(edit::categoryName(in.category)) == cat;
            static const char* const all[] = {"prop", "marker", "scripted", "trigger", "door", "switch", "enemy", "pickup", "breakable", "checkpoint", "grapple", "vehicle", "water", "cinematic", "playerstart", "imf", "light", "portal"};
            if (!known && std::find(std::begin(all), std::end(all), cat) == std::end(all)) return ToolResult::error("unknown category '" + g.value("category", "") + "'");
        }
        struct Hit {
            const edit::Instance* in;
            float d;
        };
        std::vector<Hit> hits;
        for (const auto& in : c.instances.all()) {
            if (!unit.empty() && in.key.unit != unit) continue;
            if (hasId && in.objectId != oid) continue;
            if (!cat.empty() && lower(edit::categoryName(in.category)) != cat) continue;
            if (onlySel && c.selection.contains(in.key) != selWanted) continue;
            const Json m = (layer.empty() && tag.empty() && text.empty()) ? Json() : c.meta(in.key);
            if (!text.empty() && lower(in.name).find(text) == std::string::npos && lower(in.typeName).find(text) == std::string::npos &&
                lower(m.value("label", "")).find(text) == std::string::npos)
                continue;
            if (!layer.empty() && m.value("layer", "") != layer) continue;
            if (!tag.empty() && !(m.contains("tags") && m["tags"].is_array() && std::find(m["tags"].begin(), m["tags"].end(), Json(tag)) != m["tags"].end())) continue;
            const float d = near ? glm::distance(origin, glm::vec3(in.world[3])) : 0.0f;
            if (near && d > radius) continue;
            hits.push_back({&in, d});
        }
        if (near) std::stable_sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) { return x.d < y.d; });
        const size_t offset = size_t(std::max<int64_t>(0, g.value("offset", int64_t(0)))), limit = size_t(std::clamp<int64_t>(g.value("limit", int64_t(50)), 1, 200));
        Json items = Json::array();
        for (size_t i = offset; i < hits.size() && items.size() < limit; ++i) {
            Json j = instanceBrief(c, *hits[i].in);
            if (near) j["distance"] = std::round(hits[i].d * 10) / 10;
            items.push_back(std::move(j));
        }
        Json out = {{"total", hits.size()}, {"offset", offset}, {"items", items}};
        if (offset + items.size() < hits.size()) out["next"] = {{"offset", offset + items.size()}};
        return ToolResult::ok(out.dump(2), std::to_string(items.size()) + " of " + std::to_string(hits.size()));
    };
    return t;
}

ToolDef instanceInfo(AgentServices& a) {
    ToolDef t;
    t.name = "editor_instance_info";
    t.description = "Everything the Details panel shows for ONE object, by key (unit/kind:id from editor_list_instances or the selection): name, category, "
                    "world and unit-frame position, rotation (degrees) and scale, flags (dormant, hidden, scripted, collider, enemy, created by the project), "
                    "intro script section, world bounds, editor metadata (label, layer, tags, locked, notes) and, for a light, its values (colour, radius, cone, shadow...).";
    t.inputSchema = schemaObject({{"key", {{"type", "string"}, {"description", "unit/kind:id, e.g. l2_cliffclimb/intro:3831"}}}}, {"key"});
    t.readOnlyHint = true;
    t.classify = [](const Json& g) {
        if (!g.contains("key") || !g["key"].is_string() || !keyFromName(g["key"].get<std::string>())) return refused("editor_instance_info needs key as unit/kind:id");
        Classified c;
        c.cls = Class::Read;
        return c;
    };
    t.run = [&a](Call& call) {
        EditorContext& c = a.ctx;
        c.refreshInstances();
        const auto k = keyFromName(call.args["key"].get<std::string>());
        const edit::Instance* in = k ? c.instances.find(*k) : nullptr;
        if (!in) return ToolResult::error("no instance " + call.args["key"].get<std::string>() + " (editor_list_instances)");
        Json j = instanceBrief(c, *in);
        const edit::Transform tr = edit::fromMatrix(in->local);
        j["rotationDeg"] = vec(glm::degrees(tr.rotation)), j["scale"] = vec(tr.scale);
        j["flags"] = {{"dormant", in->dormant}, {"hidden", in->hidden}, {"scripted", in->scripted}, {"collider", in->collider}, {"enemy", in->enemy}, {"createdByProject", in->editorCreated}, {"hasScriptObject", in->object}};
        j["introScriptSection"] = in->scriptId;
        if (in->bounds) j["worldBounds"] = {{"min", vec((*in->bounds)[0])}, {"max", vec((*in->bounds)[1])}};
        const Json m = c.meta(in->key);
        if (m.is_object()) j["meta"] = m;
        if (k->kind == edit::Kind::Light && c.edits)
            if (auto u = c.edits->effectiveUnit(k->unit); u && size_t(k->id) < u->environment.lights.size()) {
                const auto v = formats::LightValues::of(u->environment.lights[size_t(k->id)]);
                j["light"] = {{"position", Json(v.position)}, {"direction", Json(v.direction)}, {"color", Json(v.color)}, {"radius", v.radius}, {"coneInner", v.coneInner}, {"coneOuter", v.coneOuter}, {"shadow", v.shadow}, {"lit", v.lit}};
            }
        return ToolResult::ok(j.dump(2), keyName(*k));
    };
    return t;
}

ToolDef playTool(AgentServices& a, const char* name, const char* description, std::function<Json(const Json&)> step, std::function<Class(const Json&)> cls) {
    ToolDef t;
    t.name = name, t.description = description;
    t.classify = [name, cls](const Json& args) {
        Classified c;
        c.cls = cls(args), c.describe = std::string(name) + (args.is_object() && !args.empty() ? " " + brief(args) : std::string());
        return c;
    };
    t.run = [&a, step](Call& call) { return runStep(a, call, step(call.args), 3); };
    return t;
}

} // namespace

void registerAgentTools(AgentServices& a) {
    auto& b = a.bridge;
    b.addTool(describeState(a));
    b.addTool(listCommands(a));
    b.addTool(runCommand(a));
    b.addTool(editorStep(a));
    b.addTool(editorHelp());
    b.addTool(probeTool(a));
    b.addTool(screenshotTool(a));
    b.addTool(logTool(a));
    b.addTool(listInstances(a));
    b.addTool(instanceInfo(a));
    b.addTool(listLevels(a));
    b.addTool(openLevel(a));
    b.addTool(projectFiles(a));
    b.addTool(undoRedo(a, true));
    b.addTool(undoRedo(a, false));
    auto view = [](const Json&) { return Class::View; };
    {
        auto t = playTool(a, "play_start", "Starts Simulate (the world ticks, no player: the safe way to watch scripts, physics and events) or Play (Lara; the agent cannot press keys, only the user can steer). 'from': start | selection | camera.",
                          [](const Json& g) { return Json{{"do", g.value("mode", "simulate") == "play" ? "play" : "simulate"}, {"from", g.value("from", "start")}}; }, view);
        t.inputSchema = schemaObject({{"mode", {{"type", "string"}, {"enum", Json::array({"simulate", "play"})}}}, {"from", {{"type", "string"}, {"enum", Json::array({"start", "selection", "camera"})}}}});
        b.addTool(std::move(t));
    }
    b.addTool(playTool(a, "play_stop", "Stops Play / Simulate: a fresh world as before Play. {keep:true} keeps the selected objects' simulated transforms as one edit.",
                       [](const Json& g) { Json s = {{"do", "stop"}}; if (g.value("keep", false)) s["keep"] = true; return s; },
                       [](const Json& g) { return g.value("keep", false) ? Class::Mutate : Class::View; }));
    b.addTool(playTool(a, "play_pause", "Pauses / resumes the running Play or Simulate.", [](const Json&) { return Json{{"do", "pause"}}; }, view));
    b.addTool(playTool(a, "play_step", "Runs exactly one tick of a paused Play / Simulate.", [](const Json&) { return Json{{"do", "step"}}; }, view));
}

} // namespace ou::editor
