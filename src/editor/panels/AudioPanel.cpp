// Audio panel (docs/audio.md): a DRM's sounds (Waves, SoundPlex graphs) previewed through the editor's mixer; the
// loaded units' sound emitters (sfxmarkers) with their trigger perimeters and attenuation spheres in the viewport,
// position / trigger radius editable as project overrides; the log of what plays while the world ticks.
#include <cstdio>
#include <utility>

#include <imgui.h>
#include <imgui_stdlib.h>

#include <glm/gtc/type_ptr.hpp>

#include "editor/EditorContext.hpp"
#include "editor/Themes.hpp"

namespace ou::editor {

namespace {

const char* plexName(audio::PlexType t) {
    static const char* const kNames[] = {"Silence", "Reference", "Wave", "Stream", "Assignment", "Envelope", "ChoiceList",
                                         "MaterialList", "Selector", "Reaction", "Sequence", "Overlap", "Effect", "Oscillator"};
    return size_t(t) < std::size(kNames) ? kNames[size_t(t)] : "?";
}

void plexTree(const audio::Plex& p, int depth = 0) {
    char label[160];
    std::snprintf(label, sizeof label, "%s%s%s", plexName(p.type),
                  p.type == audio::PlexType::Wave || p.type == audio::PlexType::Reference ? (" " + std::to_string(p.id)).c_str() : "",
                  p.type == audio::PlexType::Stream ? (" " + p.stream).c_str() : "");
    if (p.children.empty()) return ImGui::BulletText("%s", label);
    if (ImGui::TreeNodeEx((void*)&p, depth < 2 ? ImGuiTreeNodeFlags_DefaultOpen : 0, "%s", label)) {
        for (const auto& c : p.children) plexTree(c, depth + 1);
        ImGui::TreePop();
    }
}

const char* conditionName(uint8_t c) { return c == audio::SfxTrigger::Enter ? "Enter" : c == audio::SfxTrigger::Exit ? "Exit" : "Init"; }
const char* actionName(uint8_t a) {
    static const char* const kNames[] = {"Start", "End", "Set variable", "Inc variable", "Dec variable"};
    return a < std::size(kNames) ? kNames[a] : "?";
}

class AudioPanel final : public Panel {
public:
    AudioPanel() : Panel("Audio", Slot::Bottom) { visible = false; }

    void draw(EditorContext& ctx) override {
        AudioWorkbench& a = ctx.audio;
        if (std::exchange(a.focus, false)) ImGui::SetNextWindowFocus();
        if (!ImGui::Begin(id().c_str(), &visible)) return ImGui::End();
        a.lines(ctx.panelLines); // while the panel shows (not behind another tab)
        if (ImGui::BeginTabBar("##audio")) {
            const std::string want = std::exchange(a.tab, std::string());
            const auto flags = [&](const char* t) { return want == t ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None; };
            if (ImGui::BeginTabItem("Sounds", nullptr, flags("Sounds"))) sounds(ctx, a), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Emitters", nullptr, flags("Emitters"))) emitters(ctx, a), ImGui::EndTabItem();
            if (ImGui::BeginTabItem("Play log", nullptr, flags("Play log"))) playLog(a), ImGui::EndTabItem();
            ImGui::EndTabBar();
        }
        ImGui::End();
    }

private:
    std::string error_, filter_;

    void sounds(EditorContext& ctx, AudioWorkbench& a) {
        if (a.source().empty() && ctx.host && ctx.host->world) error_ = a.selectSource(ctx, ctx.host->world->currentUnit().data.name);
        ImGui::SetNextItemWidth(220);
        if (ImGui::BeginCombo("Source", a.source().c_str())) {
            for (const auto& n : a.sourceNames(ctx))
                if (ImGui::Selectable(n.c_str(), n == a.source())) error_ = a.selectSource(ctx, n);
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        ImGui::SliderFloat("Volume", &a.volume, 0, 1);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        ImGui::SliderFloat("Semitones", &a.semitones, -24, 24, "%.1f");
        ImGui::SameLine();
        ImGui::Checkbox("Loop waves", &a.loop);
        ImGui::SameLine();
        ImGui::BeginDisabled(!a.playing(ctx));
        if (ImGui::Button("Stop")) a.stop(ctx);
        ImGui::SetItemTooltip("%s", a.playing(ctx) ? "Stops the preview." : "Nothing is playing.");
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("%s", a.nowPlaying.empty() ? "(silent)" : ("playing " + a.nowPlaying).c_str());
        ImGui::SetItemTooltip("Previews play on the Sfx bus of the editor's mixer (volume and pitch apply on start); the world does not hear them.");
        if (!error_.empty()) ImGui::TextColored(themeColour(Tone::Error), "%s", error_.c_str());

        const float half = ImGui::GetContentRegionAvail().x * 0.42f;
        ImGui::BeginChild("##waves", ImVec2(half, 0), ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders);
        ImGui::Text("Waves (%zu)", a.waves.size());
        if (ImGui::BeginTable("##w", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Section"), ImGui::TableSetupColumn("Rate"), ImGui::TableSetupColumn("Length");
            ImGui::TableSetupColumn("Ch / loop"), ImGui::TableSetupColumn("");
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < a.waves.size(); ++i) {
                const auto& w = a.waves[i];
                ImGui::PushID(int(i));
                ImGui::TableNextRow();
                ImGui::TableNextColumn(), ImGui::Text("%u", w.id);
                if (!w.error.empty()) {
                    ImGui::TableNextColumn(), ImGui::TextDisabled("%s", w.error.c_str());
                    ImGui::PopID();
                    continue;
                }
                ImGui::TableNextColumn(), ImGui::Text("%u Hz", w.rate);
                ImGui::TableNextColumn(), ImGui::Text("%.2f s", w.seconds);
                ImGui::TableNextColumn(), ImGui::Text("%u%s", w.channels, w.loops ? " loop" : "");
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Play")) error_ = a.playWave(ctx, i);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##graphs", ImVec2(0, 0), ImGuiChildFlags_Borders);
        ImGui::Text("SoundPlex graphs (%zu)", a.graphs.size());
        ImGui::SetItemTooltip("The graphs this unit's sound emitters start, then the DTP sections that decode to a graph naming one of the DRM's Waves or a stream.");
        for (size_t i = 0; i < a.graphs.size(); ++i) {
            ImGui::PushID(int(i));
            if (ImGui::SmallButton("Play")) error_ = a.playGraph(ctx, i);
            ImGui::SameLine();
            if (ImGui::TreeNode(a.graphs[i].label.c_str())) {
                plexTree(*a.graphs[i].plex);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
    }

    void emitters(EditorContext& ctx, AudioWorkbench& a) {
        ImGui::Checkbox("Show emitters", &a.showMarkers);
        ImGui::SameLine();
        ImGui::Checkbox("Attenuation spheres (selected)", &a.showSpheres);
        ImGui::SetItemTooltip("Yellow: full volume inside %.0f units; orange: silent beyond the sound's distance (its Assignment's, else %.0f).",
                              audio::kSoundMinDistance, audio::kSoundMaxDistance);
        ImGui::SameLine();
        ImGui::TextDisabled("green: Enter perimeter, red: Exit, grey: Init");
        const float listW = ImGui::GetContentRegionAvail().x * 0.5f;
        ImGui::BeginChild("##list", ImVec2(listW, 0), ImGuiChildFlags_ResizeX | ImGuiChildFlags_Borders);
        if (ImGui::BeginTable("##m", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Unit"), ImGui::TableSetupColumn("Id"), ImGui::TableSetupColumn("Position (world)");
            ImGui::TableSetupColumn("Triggers"), ImGui::TableSetupColumn("Sounds");
            ImGui::TableHeadersRow();
            for (size_t i = 0; i < a.markers.size(); ++i) {
                const auto& m = a.markers[i];
                const glm::vec3 w = m.world();
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                char label[96];
                std::snprintf(label, sizeof label, "%s#%zu%s", m.unit.c_str(), i, m.overridden ? " *" : "");
                if (ImGui::Selectable(label, a.selectedMarker == int(i), ImGuiSelectableFlags_SpanAllColumns)) a.selectedMarker = int(i);
                ImGui::TableNextColumn(), ImGui::Text("%u", m.marker.id);
                ImGui::TableNextColumn(), ImGui::Text("%.0f %.0f %.0f", w.x, w.y, w.z);
                ImGui::TableNextColumn(), ImGui::Text("%zu", m.marker.triggers.size());
                ImGui::TableNextColumn(), ImGui::Text("%zu", m.marker.sounds.size());
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##detail", ImVec2(0, 0), ImGuiChildFlags_Borders);
        if (a.selectedMarker >= 0 && a.selectedMarker < int(a.markers.size())) detail(ctx, a, size_t(a.selectedMarker));
        else ImGui::TextDisabled("Select a sound emitter (sfxmarker) of a loaded unit.");
        ImGui::EndChild();
    }

    void detail(EditorContext& ctx, AudioWorkbench& a, size_t row) {
        const auto m = a.markers[row]; // a copy: an edit rebuilds the list
        ImGui::Text("%s marker %zu, id %u%s", m.unit.c_str(), m.index, m.marker.id, m.overridden ? " (overridden)" : "");
        if (ImGui::Button("Focus")) ctx.camera.lookAt(m.world() + glm::vec3(1500, 1500, 900), m.world());
        const bool canEdit = ctx.edits != nullptr;
        const char* noProject = "Open or create a project: sound emitter edits are project overrides.";
        ImGui::BeginDisabled(!canEdit);
        ImGui::SameLine();
        ImGui::BeginDisabled(!m.overridden);
        if (ImGui::Button("Reset to original")) error_ = a.resetMarker(ctx, row);
        ImGui::SetItemTooltip("%s", !canEdit ? noProject : !m.overridden ? "This emitter is not overridden." : "Drops the project's override of this emitter.");
        ImGui::EndDisabled();
        glm::vec3 p = m.marker.position;
        const bool moved = ImGui::DragFloat3("Position (unit frame)", glm::value_ptr(p), 5);
        if (ImGui::IsItemActivated()) ++dragSerial_;
        if (moved) error_ = a.editMarker(ctx, row, p, std::nullopt, mergeKey(m, 0xFF));
        ImGui::EndDisabled();
        if (!canEdit) ImGui::SetItemTooltip("%s", noProject);
        ImGui::Text("Original %.1f %.1f %.1f", m.original.x, m.original.y, m.original.z);
        for (size_t t = 0; t < m.marker.triggers.size(); ++t) {
            const auto& tr = m.marker.triggers[t];
            ImGui::PushID(int(t));
            ImGui::SeparatorText(("Trigger " + std::to_string(t)).c_str());
            ImGui::Text("%s -> %s%s", conditionName(tr.condition), actionName(tr.action), tr.always ? " (always)" : "");
            if (tr.condition == audio::SfxTrigger::Init) {
                ImGui::TextDisabled("Init: runs when the unit loads; no perimeter.");
            } else {
                float r = tr.radius;
                ImGui::BeginDisabled(!canEdit);
                const bool changed = ImGui::DragFloat("Radius", &r, 5, 0, 100000, "%.0f");
                if (!canEdit) ImGui::SetItemTooltip("%s", noProject);
                if (ImGui::IsItemActivated()) ++dragSerial_;
                if (changed) error_ = a.editMarker(ctx, row, std::nullopt, std::pair<size_t, float>{t, r}, mergeKey(m, t));
                ImGui::EndDisabled();
            }
            ImGui::PopID();
        }
        ImGui::SeparatorText("Sounds");
        ImGui::TextDisabled("Inline SoundPlex graphs in the unit data: not editable (no override path for sound data).");
        for (size_t k = 0; k < m.marker.sounds.size(); ++k) {
            ImGui::PushID(int(k + 100));
            if (ImGui::SmallButton("Play")) {
                error_ = a.source() == m.unit ? "" : a.selectSource(ctx, m.unit);
                for (size_t g = 0; error_.empty() && g < a.graphs.size(); ++g)
                    if (a.graphs[g].marker == int(m.index) && a.graphs[g].label.ends_with(" sound " + std::to_string(k))) error_ = a.playGraph(ctx, g);
            }
            ImGui::SameLine();
            if (ImGui::TreeNode((void*)(intptr_t)k, "Sound %zu (max distance %.0f)", k, m.maxDistance)) {
                plexTree(m.marker.sounds[k]);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
        if (!error_.empty()) ImGui::TextColored(themeColour(Tone::Error), "%s", error_.c_str());
    }

    uint64_t dragSerial_ = 0; // bumps when a drag starts: one undo step per drag
    uint64_t mergeKey(const AudioWorkbench::MarkerRow& m, size_t field) const {
        return ((std::hash<std::string>{}(m.unit) ^ m.index << 8 ^ field) + (dragSerial_ << 40)) | 1;
    }

    void playLog(AudioWorkbench& a) {
        if (ImGui::Button("Clear")) a.log.clear();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(240);
        ImGui::InputTextWithHint("##f", "filter (marker:, script:, voice:, music var ...)", &filter_);
        ImGui::SameLine();
        ImGui::TextDisabled("%zu entries; recorded while the world ticks (Play / Simulate)", a.log.size());
        ImGui::BeginChild("##log", ImVec2(0, 0), ImGuiChildFlags_Borders);
        for (const auto& e : a.log)
            if (filter_.empty() || e.what.find(filter_) != std::string::npos) ImGui::Text("%8llu  %s", (unsigned long long)e.tick, e.what.c_str());
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20) ImGui::SetScrollHereY(1);
        ImGui::EndChild();
    }
};

} // namespace

OU_EDITOR_PANEL(AudioPanel, 2900);

} // namespace ou::editor
