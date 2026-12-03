// The Audio panel's model (docs/audio.md): sounds of a DRM (Wave sections, the SoundPlex graphs its sfxmarkers start
// and the DTPs those reference) previewed through the host Mixer on the Sfx bus (editor voices: not part of the World or
// its saves); the loaded units' sfxmarkers (ambient emitters) with their trigger perimeters and attenuation spheres,
// editable through the project's "sfxMarkers" overrides (position, trigger radius; GameSound applies them); and while
// the world ticks a log of the sounds GameSound starts and of music variable changes.
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include "audio/SoundPlex.hpp"
#include "render/Renderer.hpp"

namespace ou::game { class World; }

namespace ou::editor {

struct EditorContext;

class AudioWorkbench {
public:
    AudioWorkbench();
    ~AudioWorkbench();

    // ---- sounds of one DRM ----
    // Loaded units, then generalbank and lara, then the selected instance's object DRM.
    std::vector<std::string> sourceNames(EditorContext& ctx) const;
    std::string selectSource(EditorContext& ctx, const std::string& name); // "" = loaded
    const std::string& source() const { return source_; }
    struct WaveRow {
        uint32_t id = 0, rate = 0, frames = 0;
        uint16_t channels = 0;
        bool loops = false;
        float seconds = 0;
        std::string error;
    };
    std::vector<WaveRow> waves;
    struct GraphRow {
        std::string label;
        const audio::Plex* plex = nullptr;
        int marker = -1; // index into markers of the graph's sfxmarker; -1: a referenced DTP
        uint32_t dtp = 0;
    };
    std::vector<GraphRow> graphs;

    // ---- preview (host Mixer, Sfx bus) ----
    float volume = 1, semitones = 0;
    bool loop = false;
    std::string playWave(EditorContext& ctx, size_t row);
    std::string playGraph(EditorContext& ctx, size_t row);
    void stop(EditorContext& ctx);
    bool playing(const EditorContext& ctx) const;
    std::string nowPlaying;

    // ---- sfxmarkers of the loaded units ----
    struct MarkerRow {
        std::string unit;
        size_t index = 0;
        audio::SfxMarker marker; // overrides applied
        glm::vec3 original{0};   // unit frame, as in the data
        glm::vec3 offset{0};     // the unit's world offset
        bool overridden = false;
        float maxDistance = audio::kSoundMaxDistance; // its sounds' Assignment distance, else globalsoundinfo's
        glm::vec3 world() const { return marker.position + offset; }
    };
    std::vector<MarkerRow> markers;
    int selectedMarker = -1;
    bool showMarkers = true, showSpheres = true;
    // Position (unit frame) and / or one trigger's radius of markers[row] as a project override (one undo step; a drag
    // passes its mergeKey). Needs an open project.
    std::string editMarker(EditorContext& ctx, size_t row, std::optional<glm::vec3> unitPosition,
                           std::optional<std::pair<size_t, float>> radius, uint64_t mergeKey = 0);
    std::string resetMarker(EditorContext& ctx, size_t row);
    void lines(std::vector<render::DebugLine>& out) const; // markers, trigger perimeters, the selection's spheres

    // ---- what plays while the world ticks ----
    struct LogEntry { uint64_t tick = 0; std::string what; };
    static constexpr size_t kLogSize = 2000;
    std::deque<LogEntry> log;
    void record(game::World& w); // per tick (World::onScriptTick): music variable changes

    bool focus = false; // a request: the panel comes to the front once (editor tests)
    std::string tab;    // a request: this tab ("Sounds" | "Emitters" | "Play log") is selected once
    void update(EditorContext& ctx, double dt); // per frame: markers, the preview player, GameSound's started sounds

private:
    void refreshMarkers(EditorContext& ctx);
    void addLog(uint64_t tick, std::string what);
    std::string source_;
    std::shared_ptr<const cdc::Drm> drm_;
    std::vector<audio::SfxMarker> sourceMarkers_; // the source unit's markers (graphs point into them)
    audio::PlexBank bank_;
    std::unique_ptr<audio::SoundPlayer> player_;
    audio::SoundPlayer::Handle handle_ = 0;
    audio::VoiceId voice_ = 0;
    std::vector<std::shared_ptr<const cdc::Drm>> keep_; // DRMs whose Waves / DTPs the preview bank and mixer hold
    std::pair<uint64_t, uint64_t> markersOf_{~0ull, ~0ull}; // (unitsVersion, overrides version) markers were read at
    const game::World* markersWorld_ = nullptr;
    std::array<uint8_t, 256> vars_{};
    const game::World* varsWorld_ = nullptr;
};

std::optional<std::string> audioStep(EditorContext& c, const std::string& d, const nlohmann::json& s);
std::optional<nlohmann::json> audioProbe(EditorContext& c, const std::string& name);

} // namespace ou::editor
