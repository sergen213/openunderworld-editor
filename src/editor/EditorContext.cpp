#include "editor/EditorContext.hpp"

#include <algorithm>
#include <cstdio>

#include <imgui.h>

#include "formats/Overrides.hpp"

namespace ou::editor {

EditorContext::EditorContext() {
    // Every history change re-reads the index once no drag is open (moves keep instance identity; deletes, duplicates
    // and type changes re-enter the unit, which the index follows by its own signature too).
    history.subscribe([this](edit::History::Event e, const edit::Transaction*) {
        ++historyRevision;
        if (e != edit::History::Event::Saved && e != edit::History::Event::Cleared) indexStale_ = true;
    });
}

// ---------------------------------------------------------------------------------------------------------- project

void EditorContext::attachEdits() {
    if (!originals) originals = edit::originalUnits(*host->bigfile);
    edits = std::make_unique<edit::Commands>(*project, history, originals);
    edits->hooks.moved = [this](const std::string&, int32_t uid, const glm::mat4& world) { moveMeshes(uid, world); };
    edits->hooks.beforeReenter = [this] { host->rebuildScene(); }; // the cached unit scenes predate the overrides
    edits->hooks.afterReenter = [this] { indexStale_ = true; };
    edits->hooks.unitDataChanged = [this](const std::string&) { sceneStale_ = true; }; // IMF / light: re-decode
    edits->hooks.preview = [this](auto& set) { lightPreviewLayer(*this, set); };     // disabled / solo lights
    edits->attach(host->world, host->bigfile); // publishes the project's overrides (throws cdc::FormatError)
}

void EditorContext::reenter() {
    host->world->reenterUnit();
    host->rebuildScene();
    indexStale_ = true;
}

void EditorContext::moveMeshes(int32_t uid, const glm::mat4& world) {
    const auto& meshes = host->scene->meshes;
    for (size_t m = 0; m < meshes.size(); ++m)
        if (edit::introUidOfMesh(meshes[m].origin) == uid && !host->renderer->setMeshTransform(m, world)) sceneStale_ = true;
}

std::string EditorContext::newProject(const std::filesystem::path& dir, std::string name) {
    if (gameDir.empty()) return "the game directory is unknown: start the editor with --game-dir";
    if (dir.empty()) return "choose a directory";
    if (name.empty()) name = std::filesystem::absolute(dir).filename().string();
    try {
        edit::Project::create(dir, name, gameDir);
    } catch (const std::exception& e) { // ProjectError, filesystem_error
        return e.what();
    }
    return openProject(dir);
}

std::string EditorContext::openProject(const std::filesystem::path& dir) {
    if (mode != Mode::Edit) return "stop Play / Simulate first";
    std::optional<edit::Project> next;
    try {
        next.emplace(edit::Project::open(dir));
    } catch (const std::exception& e) {
        return e.what();
    }
    if (project) closeProject();
    project = std::move(next);
    try {
        attachEdits();
    } catch (const std::exception& e) { // a malformed document or an unknown unit: nothing stays published
        const std::string why = project->dir().string() + ": " + e.what();
        closeProject();
        return why;
    }
    reenter();
    addRecent(project->dir());
    lastAutosave = Notifications::now();
    std::fprintf(stderr, "ou-editor: project %s open (%s, %zu level documents)\n", project->name().c_str(), project->dir().c_str(),
                 project->documents().size());
    if (!gameDir.empty() && !project->gameDir().empty() && std::filesystem::path(project->gameDir()) != gameDir)
        notify.warn("the project was made for the game in " + project->gameDir().string() + ", not " + gameDir.string());
    if (const auto units = project->recoverable(); !units.empty()) {
        std::string list;
        for (const auto& u : units) list += (list.empty() ? "" : ", ") + u;
        prompt = Prompt{"Recover Autosave",
                        "Autosaved changes newer than the saved project exist for: " + list +
                            ".\nRecover them (they replace those levels' documents, unsaved) or ignore them (they stay in .autosave/ "
                            "until the next save)?",
                        "", false, {"Recover", "Ignore"}, [units](EditorContext& c, size_t b, const std::string&) {
                            if (b != 0 || !c.project) return;
                            for (const auto& u : units) c.project->recover(u);
                            c.recovered = true;
                            try {
                                c.attachEdits(); // republish the recovered documents
                            } catch (const std::exception& e) {
                                c.notify.error(std::string("recovered documents: ") + e.what());
                            }
                            c.reenter();
                            c.notify.info("recovered " + std::to_string(units.size()) + " level document(s) from the autosave");
                        }};
    }
    return "";
}

void EditorContext::closeProject() {
    if (!project) return;
    edits.reset();
    history.clear();
    history.setApplier({});
    project.reset();
    recovered = settingsDirty = false;
    formats::clearUnitOverrides();
    if (mode == Mode::Edit) reenter(); // else Stop's restore reloads it
    std::fprintf(stderr, "ou-editor: project closed\n");
}

bool EditorContext::saveProject() {
    if (!project) return false;
    if (edits) edits->flush();
    try {
        project->save(originals);
    } catch (const std::exception& e) {
        notify.error(e.what());
        return false;
    }
    history.markSaved();
    recovered = settingsDirty = false;
    notify.status("Saved " + project->name() + " (" + project->dir().string() + ")");
    std::fprintf(stderr, "ou-editor: project %s saved\n", project->name().c_str());
    return true;
}

void EditorContext::autosave() {
    lastAutosave = Notifications::now();
    if (!dirty()) return;
    try {
        project->autosave();
        notify.status("Autosaved " + project->name());
    } catch (const std::exception& e) {
        notify.error(std::string("autosave: ") + e.what());
    }
}

void EditorContext::confirmDiscard(const std::string& what, std::function<void(EditorContext&)> then) {
    if (!dirty()) return then(*this);
    prompt = Prompt{"Unsaved Changes", project->name() + " has unsaved changes. Save them before " + what + "?", "", false,
                    {"Save", "Discard", "Cancel"}, [then = std::move(then)](EditorContext& c, size_t b, const std::string&) {
                        if (b == 0 && c.saveProject()) then(c);
                        else if (b == 1) then(c);
                    }};
}

std::string EditorContext::editBlocked() const {
    if (!project) return "Open or create a project first (File > New Project / Open Project).";
    if (mode != Mode::Edit) return "Stop Play / Simulate first: edits apply to the edit-time world.";
    return "";
}

bool EditorContext::report(const edit::Result& r) {
    if (!r.ok) notify.error(r.error);
    for (const auto& w : r.warnings) notify.warn(w);
    return r.ok;
}

void EditorContext::settle() {
    if (dragActive && !ImGui::IsAnyItemActive() && !transformDrag) { // the drag's control was released: one transaction, published now
        if (edits) edits->endDrag();
        dragActive = false;
    }
    if (dragActive) return;
    if (edits) edits->flush(); // a drag publishes at its end
    if (sceneStale_) host->rebuildScene(), sceneStale_ = false;
    if (indexStale_) instances.invalidate(), indexStale_ = false;
    const double minutes = prefs.get("/autosaveMinutes", 5.0);
    if (project && minutes > 0 && Notifications::now() - lastAutosave > minutes * 60) autosave();
}

nlohmann::json EditorContext::meta(const edit::Key& k) const { return edits ? edits->meta(k) : nlohmann::json::object(); }

std::vector<std::string> EditorContext::recentProjects() const { return prefs.get("/recentProjects", std::vector<std::string>{}); }

void EditorContext::addRecent(const std::filesystem::path& dir) {
    auto list = recentProjects();
    std::erase(list, dir.string());
    list.insert(list.begin(), dir.string());
    if (list.size() > 8) list.resize(8);
    prefs.set("/recentProjects", list);
    prefs.save();
}

std::string EditorContext::play(Mode m) {
    if (mode != Mode::Edit) return mode == m ? "" : "already playing; stop first";
    try {
        snapshot = save::capture(*host->world);
    } catch (const std::exception& e) {
        notify.error(std::string("cannot snapshot the world for ") + (m == Mode::Play ? "Play" : "Simulate") + ": " + e.what());
        return std::string("snapshot failed: ") + e.what();
    }
    if (dirty()) autosave(); // a crash while playing loses nothing
    markTicks = playTicks = host->world->ticks();
    mode = m, paused = false, gameInput = m == Mode::Play && viewportHovered;
    std::fprintf(stderr, "ou-editor: %s at tick %llu\n", m == Mode::Play ? "play" : "simulate", (unsigned long long)host->world->ticks());
    return "";
}

void EditorContext::stop() {
    if (mode == Mode::Edit) return;
    std::fprintf(stderr, "ou-editor: stop at tick %llu, world restored\n", (unsigned long long)host->world->ticks());
    if (snapshot) host->restore(*std::exchange(snapshot, std::nullopt));
    mode = Mode::Edit, paused = false, gameInput = false;
}

void EditorContext::togglePause() {
    if (mode != Mode::Edit) paused = !paused;
}

void EditorContext::openLevel(const std::string& unit, std::optional<game::Spawn> spawn) {
    stop(); // a running session ends first (its restore runs before the load)
    selection.clear();
    host->enterUnit(unit, spawn);
    std::fprintf(stderr, "ou-editor: open level %s\n", unit.c_str());
}

void EditorContext::startChapter(int chapter) {
    stop();
    selection.clear();
    host->startChapter(chapter);
}

void EditorContext::screenshot() {
    host->screenshot("ou-editor-" + std::to_string(frames) + ".ppm");
}

void EditorContext::refreshInstances() {
    const game::World& w = *host->world;
    bool rebuilt;
    if (mode == Mode::Edit) {
        rebuilt = instances.refresh(w, objectList, host->scene);
    } else { // script objects and enemies change while ticking: re-read only when units load
        rebuilt = w.unitsVersion() != indexedUnits_;
        if (rebuilt) instances.build(w, objectList, host->scene);
    }
    if (host->sceneVersion != indexedScene_ && !rebuilt) instances.build(w, objectList, host->scene), rebuilt = true;
    indexedUnits_ = w.unitsVersion();
    const bool newScene = host->sceneVersion != indexedScene_;
    indexedScene_ = host->sceneVersion;
    if (!rebuilt) return;
    if (newScene && project) // a scene upload placed the meshes as the cached unit scenes have them: moved intros back
        for (const auto& in : instances.all())
            if (in.key.kind == edit::Kind::Intro && !in.meshes.empty()) {
                const auto* doc = project->find(in.key.unit);
                const bool moved = doc && (!doc->get("intros", std::to_string(in.key.id)).is_null() || !doc->get("added", std::to_string(in.key.id)).is_null());
                if (moved)
                    for (const size_t m : in.meshes) host->renderer->setMeshTransform(m, in.world);
            }
    ++instancesRevision;
    selection.retain([&](const edit::Key& k) { return instances.find(k) != nullptr; });
    if (!selection.unit().empty() && std::ranges::none_of(w.units(), [&](const auto& u) { return u.data.name == selection.unit(); }))
        selection.clear();
}

const edit::Instance* EditorContext::primaryInstance() const {
    const edit::Key* k = selection.primary();
    return k ? instances.find(*k) : nullptr;
}

std::optional<glm::vec3> EditorContext::position(const edit::Key& k) const {
    if (k.kind == edit::Kind::Intro)
        if (const script::Object* o = host->world->script().find(int32_t(k.id))) return host->world->objectOrigin(o->uid).value_or(o->pos);
    if (const edit::Instance* in = instances.find(k)) return glm::vec3(in->world[3]);
    return std::nullopt;
}

std::optional<glm::vec3> EditorContext::selectionPosition() const {
    const edit::Key* k = selection.primary();
    return k ? position(*k) : std::nullopt;
}

void EditorContext::focusSelection() {
    const auto at = selectionPosition();
    if (!at) return;
    camera.lookAt(*at - camera.forward() * 800.0f, *at);
}

Panel* EditorContext::panel(std::string_view id) const {
    for (const auto& p : panels)
        if (p->id() == id) return p.get();
    return nullptr;
}

} // namespace ou::editor
