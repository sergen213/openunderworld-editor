#include "editor/EditorContext.hpp"

#include <cstdio>

namespace ou::editor {

std::string EditorContext::play(Mode m) {
    if (mode != Mode::Edit) return mode == m ? "" : "already playing; stop first";
    try {
        snapshot = save::capture(*host->world);
    } catch (const std::exception& e) {
        notify.error(std::string("cannot snapshot the world for ") + (m == Mode::Play ? "Play" : "Simulate") + ": " + e.what());
        return std::string("snapshot failed: ") + e.what();
    }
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
    indexedUnits_ = w.unitsVersion();
    if (!rebuilt) return;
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
