// The editor's gameplay services: the event-graph runtime on the live World (docs/event-graph.md), the Animation
// workbench's per-frame update and Lara's transition log (docs/animation.md).
#include <cstdio>

#include <imgui.h>

#include "app/game/Sound.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {

void EditorContext::updateGameplay() {
    game::World& w = *host->world;
    if (!w.onScriptTick) { // a World the editor has not hooked yet (start; World::reloaded carries the hook)
        w.onScriptTick = [this](game::World& world) {
            graphRuntime.tick(world);
            anim.record(world);
            audio.record(world);
        };
        w.script().onCall = [this, prev = w.script().onCall](int32_t from, int32_t to, int16_t vt) {
            if (prev) prev(from, to, vt);
            ++observedCalls[{from, to, vt}];
        };
        graphRuntime.host.playSound = [this](uint32_t dtp) {
            if (!host->sound) return false;
            host->sound->menuSound(dtp);
            return true;
        };
        graphRuntime.host.startEffect = [this](const std::string& object, int def, const glm::mat4& m, int32_t owner) {
            return host->startEffect && host->startEffect(object, def, m, owner);
        };
    }
    anim.update(*this, ImGui::GetIO().DeltaTime);
    audio.update(*this, ImGui::GetIO().DeltaTime);
    effects.update(*this, ImGui::GetIO().DeltaTime);
    const std::string source = project ? project->dir().string() + "#" + std::to_string(project->graphsVersion()) : std::string();
    if (source == graphsSource_) return;
    graphsSource_ = source;
    std::vector<game::graph::Graph> graphs;
    if (project)
        for (const auto& [unit, j] : project->graphs()) {
            try {
                graphs.push_back(game::graph::fromJson(j));
            } catch (const std::exception& e) { // the project validates on every change: a bug if it happens
                std::fprintf(stderr, "ou-editor: error: event graph %s: %s\n", unit.c_str(), e.what());
            }
        }
    graphRuntime.setGraphs(std::move(graphs));
}

const script::Runtime& EditorContext::scriptView(bool* preview) {
    const game::World& w = *host->world;
    const bool own = !w.script().objects().empty() || w.units().empty();
    if (preview) *preview = !own;
    if (own) return w.script();
    if (!scriptPreview_ || previewOf_ != std::pair(&w, w.unitsVersion())) {
        previewOf_ = {&w, w.unitsVersion()};
        scriptPreview_ = std::make_unique<script::Runtime>();
        scriptPreview_->setBigfile(host->bigfile);
        std::vector<script::UnitRef> refs;
        for (const auto& u : w.units()) refs.push_back({u.data.name, u.data.drm, u.offset});
        try {
            scriptPreview_->setUnits(refs);
        } catch (const std::exception& e) { // cdc::FormatError: shown as no objects
            std::fprintf(stderr, "ou-editor: script preview: %s\n", e.what());
        }
    }
    return *scriptPreview_;
}

} // namespace ou::editor
