#include "editor/EditorContext.hpp"

#include <algorithm>
#include <cmath>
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
    if (mode == Mode::Edit) reenter(); // else Stop's fresh World loads without them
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
                    {"Save", "Don't Save", "Cancel"}, [then = std::move(then)](EditorContext& c, size_t b, const std::string&) {
                        if (b == 0 && c.saveProject()) then(c);
                        else if (b == 1) then(c);
                    }};
}

bool EditorContext::requestClose() {
    ++closeRequests;
    closeAllowed = !dirty();
    // Another prompt up (a second close click, a rename): it is answered first; then the close is asked again.
    if (!closeAllowed && !prompt) confirmExit();
    return closeAllowed;
}

void EditorContext::confirmExit() {
    if (!dirty()) return host->quit();
    prompt = Prompt{"Unsaved Changes", project->name() + " has unsaved changes. Save them before closing the editor?", "", false,
                    {"Save", "Don't Save", "Cancel"}, [](EditorContext& c, size_t b, const std::string&) {
                        if (b == 0 && c.saveProject()) c.host->quit();
                        else if (b == 1) { // dropped on purpose: no exit autosave, and older autosaves are not offered again
                            c.discardOnExit = true;
                            c.project->discardAutosaves();
                            c.host->quit();
                        }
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

std::variant<std::tuple<std::string, game::Spawn, glm::vec3>, std::string> EditorContext::playTarget(PlayFrom from) const {
    const game::World& w = *host->world;
    std::string unit;
    glm::vec3 at{0};
    if (from == PlayFrom::Selection) {
        const edit::Key* k = selection.primary();
        if (!k) return std::string("Select a player start or any instance first.");
        const auto p = position(*k);
        if (!p) return std::string("The selection has no position.");
        unit = k->unit, at = *p;
    } else if (from == PlayFrom::Camera) {
        const auto hit = pickRay(edit::Ray{camera.position, {0, 0, -1}}, false); // collision only: what Lara can stand on
        if (!hit) return std::string("No ground below the editor camera.");
        at = hit->point;
        if (const auto k = hit->uid ? instances.keyForUid(hit->uid) : std::nullopt) unit = k->unit;
        // shortcut: terrain hits take the unit of the nearest indexed instance; a per-unit collision lookup would be exact
        float best = INFINITY;
        if (unit.empty())
            for (const auto& in : instances.all())
                if (const float d = glm::distance(glm::vec3(in.world[3]), at); d < best) best = d, unit = in.key.unit;
        if (unit.empty()) unit = w.currentUnit().data.name;
    } else {
        return std::string("the level start needs no place");
    }
    const auto u = std::ranges::find_if(w.units(), [&](const game::LoadedUnit& l) { return l.data.name == unit; });
    if (u == w.units().end()) return unit + " is not loaded.";
    // 20 units up: World::placePlayer drops Lara onto the floor below, never through a surface she was put on
    return std::tuple{unit, game::Spawn{at - u->offset + glm::vec3(0, 0, 20), camera.yaw}, at};
}

std::string EditorContext::play(Mode m, PlayFrom from) {
    if (mode != Mode::Edit) return mode == m ? "" : "already playing; stop first";
    const game::World& w = *host->world;
    PlaySession s;
    if (from != PlayFrom::Start) {
        auto t = playTarget(from);
        if (const auto* why = std::get_if<std::string>(&t)) return notify.error(*why), *why;
        auto& [unit, spawn, at] = std::get<0>(t);
        s.from = {unit, spawn}, s.fromWorld = at;
    }
    if (dirty()) autosave(); // a crash while playing loses nothing
    // the Edit world never ticks: its current unit is the one it loaded (editUnit is only what was asked: a load can fail)
    s.unit = w.currentUnit().data.name;
    s.spawn = editUnit == s.unit ? editSpawn : std::nullopt;
    s.chapter = w.chapter, s.editHash = w.stateHash();
    s.camera = camera, s.selection = selection.keys();
    for (const auto& o : w.script().objects())
        if (auto p = runtimePlacement(o.uid)) s.origins[o.uid] = *p;
    // enemies appear with the first tick, at their intro's placement: that is their start
    for (const auto& in : instances.all())
        if (in.key.kind == edit::Kind::Intro && !s.origins.contains(int32_t(in.key.id)))
            s.origins[int32_t(in.key.id)] = RuntimePlacement{glm::vec3(in.world[3]), std::nullopt};
    if (s.from) host->playFrom(s.from->first, s.from->second);
    lastEditHash = s.editHash;
    session = std::move(s);
    markTicks = playTicks = w.ticks();
    mode = m, paused = false, gameInput = m == Mode::Play && viewportHovered;
    std::fprintf(stderr, "ou-editor: %s at tick %llu from %s (edit world %s, state %016llx)\n", m == Mode::Play ? "play" : "simulate",
                 (unsigned long long)w.ticks(), from == PlayFrom::Start ? "the level start" : from == PlayFrom::Selection ? "the selection" : "the camera",
                 session->unit.c_str(), (unsigned long long)session->editHash);
    return "";
}

std::optional<EditorContext::RuntimePlacement> EditorContext::runtimePlacement(int32_t uid) const {
    const game::World& w = *host->world;
    for (const auto& e : w.enemies().all())
        if (e->uid() == uid) return RuntimePlacement{e->position(), std::nullopt};
    if (const script::Object* o = w.script().find(uid)) return RuntimePlacement{w.objectOrigin(uid).value_or(o->pos), o->rot};
    return std::nullopt;
}

namespace {
bool changed(const EditorContext::RuntimePlacement& was, const EditorContext::RuntimePlacement& now) {
    return glm::distance(now.origin, was.origin) > 1 || (now.rot && was.rot && glm::distance(*now.rot, *was.rot) > 1e-3f);
}
} // namespace

std::vector<int32_t> EditorContext::runtimeMoved() const {
    std::vector<int32_t> out;
    if (session)
        for (const auto& [uid, was] : session->origins)
            if (const auto now = runtimePlacement(uid); now && changed(was, *now)) out.push_back(uid);
    return out;
}

std::vector<std::pair<edit::Key, edit::Transform>> EditorContext::runtimeChanges() const {
    std::vector<std::pair<edit::Key, edit::Transform>> out;
    if (!session || !edits) return out;
    for (const auto& k : selection.keys()) {
        if (k.kind != edit::Kind::Intro || edits->locked(k)) continue;
        const auto was = session->origins.find(int32_t(k.id));
        const auto now = runtimePlacement(int32_t(k.id));
        auto t = edits->transform(k);
        if (was == session->origins.end() || !now || !t || !changed(was->second, *now)) continue;
        t->position += now->origin - was->second.origin; // the origin's change: an origin off the intro's keeps its offset
        if (now->rot && was->second.rot && glm::distance(*now->rot, *was->second.rot) > 1e-3f) t->rotation = *now->rot;
        out.emplace_back(k, *t);
    }
    return out;
}

void EditorContext::stop(bool keep) {
    if (mode == Mode::Edit) return;
    std::fprintf(stderr, "ou-editor: stop at tick %llu, fresh world\n", (unsigned long long)host->world->ticks());
    if (keep) {
        pendingKeep = runtimeChanges();
        if (pendingKeep.empty()) notify.info("Keep Simulation Changes: no selected placed object moved.");
    }
    if (session) {
        reloadWorld(session->unit, session->spawn, session->chapter); // the Edit world was a fresh load of this
        camera = session->camera;
        pendingSelection = session->selection;
    }
    session.reset();
    mode = Mode::Edit, paused = false, stepPending = false, gameInput = false;
}

std::string EditorContext::restart() {
    if (mode == Mode::Edit || !session) return "Nothing is running.";
    reloadWorld(session->unit, session->spawn, session->chapter);
    if (session->from) host->playFrom(session->from->first, session->from->second); // deferred after the reload
    markTicks = playTicks = 0, paused = false;
    std::fprintf(stderr, "ou-editor: restart\n");
    return "";
}

bool EditorContext::restored() const { return mode == Mode::Edit && lastEditHash && host->world->stateHash() == *lastEditHash; }

void EditorContext::togglePause() {
    if (mode != Mode::Edit) paused = !paused;
}

void EditorContext::openLevel(const std::string& unit, std::optional<game::Spawn> spawn) {
    stop(); // a running session ends first
    selection.clear(), pendingSelection.clear(), pendingKeep.clear();
    editUnit = unit, editSpawn = spawn;
    reloadWorld(unit, spawn, host->world->chapter); // a fresh World: what Stop brings back exactly
    prefs.touchRecent("/recent/levels", unit); // File > Recent Levels
    std::fprintf(stderr, "ou-editor: open level %s\n", unit.c_str());
}

void EditorContext::startChapter(int chapter) {
    stop();
    selection.clear(), pendingSelection.clear(), pendingKeep.clear();
    editUnit.clear(), editSpawn.reset(); // the chapter's start unit at its player intro
    host->startChapter(chapter);
}

std::string EditorContext::screenshot() {
    std::filesystem::path dir = ".";
    if (project) {
        std::error_code ec;
        std::filesystem::create_directories(project->dir() / "screenshots", ec);
        if (!ec) dir = project->dir() / "screenshots";
    }
    lastScreenshot = dir / ("ou-editor-" + std::to_string(frames) + ".ppm");
    host->screenshot(lastScreenshot);
    return lastScreenshot.string();
}

void EditorContext::reloadWorld(const std::string& unit, std::optional<game::Spawn> spawn, int chapter) {
    host->reloadWorld(unit, spawn, chapter);
    reloadAsked_ = frames;
}

void EditorContext::worldReplaced() {
    world_ = host->world;
    runtime.worldReplaced(*world_);
    reloadAsked_.reset();
    indexedUnits_ = UINT64_MAX;
    instances.invalidate();
    if (edits) try {
            edits->attach(host->world, host->bigfile); // the old World is gone; the overrides are what it was loaded with
        } catch (const std::exception& e) {
            notify.error(std::string("edits on the new world: ") + e.what());
        }
    if (!pendingSelection.empty()) { // refreshInstances drops the keys this World does not have
        selection.clear();
        for (const auto& k : std::exchange(pendingSelection, {})) selection.add(k);
    }
    if (!pendingKeep.empty() && edits) {
        std::vector<edit::Key> keys;
        std::vector<edit::Transform> ts;
        for (auto& [k, t] : std::exchange(pendingKeep, {})) keys.push_back(k), ts.push_back(t);
        if (report(edits->setTransform(keys, ts)))
            notify.info("Kept the simulation's transforms of " + std::to_string(keys.size()) + " object(s) (undoable).");
    }
    pendingKeep.clear();
}

void EditorContext::refreshInstances() {
    if (host->world != world_) worldReplaced();
    else if (reloadAsked_ && frames > *reloadAsked_) { // the request ran at this frame's start and the World stayed
        reloadAsked_.reset(), pendingSelection.clear(), pendingKeep.clear();
        notify.error("The level did not load (see the Log): the previous world stays.");
    }
    const game::World& w = *host->world;
    bool rebuilt;
    // Edit never ticks, so the World has no script objects: categories come from the preview (scriptView)
    const script::Runtime* kinds = mode == Mode::Edit ? &scriptView() : nullptr;
    if (mode == Mode::Edit) {
        rebuilt = instances.refresh(w, objectList, host->scene, kinds);
    } else { // script objects and enemies change while ticking: re-read only when units load
        rebuilt = w.unitsVersion() != indexedUnits_;
        if (rebuilt) instances.build(w, objectList, host->scene);
    }
    if (host->sceneVersion != indexedScene_ && !rebuilt) instances.build(w, objectList, host->scene, kinds), rebuilt = true;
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

void EditorContext::openLog(Severity s) {
    if (Panel* p = panel("Log")) p->visible = true, ImGui::SetWindowFocus(p->id().c_str());
    logFocus = s;
}

} // namespace ou::editor
