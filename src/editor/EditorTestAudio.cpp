// Editor-test steps and probes for the Audio and Effects panels (docs/audio.md, docs/effects.md):
//   {"do": "audio-source", "name": "l2_cliffclimb"}
//   {"do": "audio-play", "wave": i} | {"do": "audio-play", "graph": i}  (+ "volume", "semitones", "loop")
//   {"do": "audio-stop"}   every audio step brings the panel forward; "tab" picks its tab (default Sounds / Emitters)
//   {"do": "audio-select-marker", "unit": u, "index": i}    "index": -1 = the unit's first Enter / Start marker
//   {"do": "audio-marker-set", "unit": u, "index": i, "world": [x, y, z] | "position": [unit frame], "radius": {"0": r}}
//   {"do": "audio-marker-reset", "unit": u, "index": i}
//   {"do": "fx-select", "object": name} | {"do": "fx-select", "selection": true}
//   {"do": "fx-preview", "on": b, "def": i}                  def omitted: the birth records
//   {"do": "fx-tweak", "def": i, "rate": x, "life": frames, "sizeScale": x, "velocityScale": x, "rgba": n} (key colours)
// Probes: audio.source, audio.waves, audio.graphs, audio.playing, audio.voices (mixer), audio.markers,
// audio.marker.<unit>.<i>.{x,y,z,radius<t>,overridden}, audio.selected, audio.log, audio.log.markers,
// audio.log.musicVars, audio.log.contains.<text>; fx.object, fx.particles, fx.glows, fx.ribbons, fx.bolts, fx.lights, fx.events, fx.birth,
// fx.tweaked, fx.previewing, fx.started, fx.live (the preview owner has effects), fx.count.{particles,emitters,glows,
// ribbons,bolts} (the whole fx::System).
#include <algorithm>

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include "app/game/EditorHooks.hpp"
#include "audio/Mixer.hpp"
#include "editor/EditorContext.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {

namespace {

int markerRow(EditorContext& c, const nlohmann::json& s) {
    const std::string unit = s.value("unit", c.host->world->currentUnit().data.name);
    const int index = s.value("index", 0);
    const auto& m = c.audio.markers;
    for (size_t i = 0; i < m.size(); ++i) {
        if (m[i].unit != unit) continue;
        if (index >= 0 && m[i].index == size_t(index)) return int(i);
        if (index < 0 && std::ranges::any_of(m[i].marker.triggers, [](const audio::SfxTrigger& t) {
                return t.condition == audio::SfxTrigger::Enter && t.action == audio::SfxTrigger::Start && t.radius > 0;
            }))
            return int(i);
    }
    return -1;
}

glm::vec3 vec(const nlohmann::json& j) { return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()}; }

} // namespace

static std::optional<std::string> audioStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    AudioWorkbench& a = c.audio;
    if (d.rfind("audio-", 0) == 0) a.focus = true, a.tab = s.value("tab", d == "audio-source" || d == "audio-play" ? "Sounds" : "Emitters");
    if (d == "audio-source") return a.selectSource(c, s.value("name", std::string()));
    if (d == "audio-play") {
        a.volume = s.value("volume", 1.0f), a.semitones = s.value("semitones", 0.0f), a.loop = s.value("loop", false);
        if (s.contains("wave")) return a.playWave(c, s["wave"].get<size_t>());
        if (s.contains("graph")) return a.playGraph(c, s["graph"].get<size_t>());
        return std::string("audio-play needs \"wave\" or \"graph\"");
    }
    if (d == "audio-stop") return a.stop(c), std::string();
    if (d == "audio-select-marker" || d == "audio-marker-set" || d == "audio-marker-reset") {
        c.audio.update(c, 0); // markers as published now
        const int row = markerRow(c, s);
        if (row < 0) return std::string("no such sound emitter");
        if (d == "audio-select-marker") return a.selectedMarker = row, std::string();
        if (d == "audio-marker-reset") return a.resetMarker(c, size_t(row));
        std::optional<glm::vec3> pos;
        if (s.contains("world")) pos = vec(s["world"]) - a.markers[row].offset;
        if (s.contains("position")) pos = vec(s["position"]);
        std::string err;
        if (pos) err = a.editMarker(c, size_t(row), pos, std::nullopt);
        if (err.empty() && s.contains("radius"))
            for (const auto& [t, r] : s["radius"].items()) {
                err = a.editMarker(c, size_t(row), std::nullopt, std::pair<size_t, float>{std::stoul(t), r.get<float>()});
                if (!err.empty()) break;
            }
        return err;
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> audioProbe(EditorContext& c, const std::string& name) {
    AudioWorkbench& a = c.audio;
    if (name.rfind("audio.", 0) != 0) return std::nullopt;
    if (name == "audio.source") return a.source();
    if (name == "audio.waves") return a.waves.size();
    if (name == "audio.graphs") return a.graphs.size();
    if (name == "audio.playing") return a.playing(c);
    if (name == "audio.voices") return c.host && c.host->mixer ? c.host->mixer->activeVoices() : 0;
    if (name == "audio.markers") return a.markers.size();
    if (name == "audio.selected") return a.selectedMarker;
    if (name == "audio.log") return a.log.size();
    if (name.rfind("audio.log.contains.", 0) == 0) {
        const std::string text = name.substr(19);
        return std::ranges::count_if(a.log, [&](const AudioWorkbench::LogEntry& e) { return e.what.find(text) != std::string::npos; });
    }
    if (name == "audio.log.markers" || name == "audio.log.musicVars") {
        const std::string prefix = name == "audio.log.markers" ? "marker:" : "music var";
        return std::ranges::count_if(a.log, [&](const AudioWorkbench::LogEntry& e) { return e.what.rfind(prefix, 0) == 0; });
    }
    // audio.marker.<unit>.<index>.<field>
    if (name.rfind("audio.marker.", 0) != 0) return std::nullopt;
    const std::string rest = name.substr(13);
    const size_t f = rest.rfind('.'), u = f == std::string::npos || f == 0 ? std::string::npos : rest.rfind('.', f - 1);
    if (f == std::string::npos || u == std::string::npos) return std::nullopt;
    const std::string unit = rest.substr(0, u), field = rest.substr(f + 1);
    const size_t index = std::stoul(rest.substr(u + 1, f - u - 1));
    for (const auto& m : a.markers) {
        if (m.unit != unit || m.index != index) continue;
        const glm::vec3 w = m.world();
        if (field == "x") return w.x;
        if (field == "y") return w.y;
        if (field == "z") return w.z;
        if (field == "overridden") return m.overridden;
        if (field.rfind("radius", 0) == 0) {
            const size_t t = std::stoul(field.substr(6));
            return t < m.marker.triggers.size() ? nlohmann::json(m.marker.triggers[t].radius) : nlohmann::json();
        }
    }
    return nlohmann::json();
}

static std::optional<std::string> fxStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    FxWorkbench& f = c.effects;
    if (d.rfind("fx-", 0) == 0) f.focus = true;
    if (d == "fx-select") return s.value("selection", false) ? f.fromSelection(c) : f.select(c, s.value("object", std::string()));
    if (d == "fx-preview") {
        if (!s.value("on", true)) return f.stopPreview(c), std::string();
        return f.preview(c, s.value("def", -1));
    }
    if (d == "fx-tweak") {
        const int def = s.value("def", 0);
        if (!f.edited || def < 0 || def >= int(f.edited->particles.size())) return std::string("no particle definition " + std::to_string(def));
        fx::ParticleDef& p = f.edited->particles[def];
        if (s.contains("rate")) p.rate = s["rate"].get<float>();
        if (s.contains("life")) p.life = s["life"].get<uint16_t>();
        if (s.contains("velocityScale")) p.velocity *= s["velocityScale"].get<float>();
        if (s.contains("sizeScale"))
            for (auto& k : p.keys)
                if (k.size >= 0) k.size *= s["sizeScale"].get<float>();
        if (s.contains("rgba"))
            for (auto& k : p.keys) k.rgba = s["rgba"].get<uint32_t>();
        f.tweaked = true;
        return std::string();
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> fxProbe(EditorContext& c, const std::string& name) {
    const FxWorkbench& f = c.effects;
    if (name.rfind("fx.", 0) != 0) return std::nullopt;
    if (name == "fx.object") return f.object;
    if (name == "fx.particles") return f.original ? f.original->particles.size() : 0;
    if (name == "fx.glows") return f.original ? f.original->glows.size() : 0;
    if (name == "fx.ribbons") return f.original ? f.original->ribbons.size() : 0;
    if (name == "fx.bolts") return f.original ? f.original->bolts.size() : 0;
    if (name == "fx.lights") return f.original ? f.original->lights.size() : 0;
    if (name == "fx.events") return f.original ? f.original->events.size() : 0;
    if (name == "fx.birth") return f.birthRecords();
    if (name == "fx.tweaked") return f.tweaked;
    if (name == "fx.previewing") return f.previewing;
    if (name == "fx.started") return f.started;
    if (name == "fx.live") return f.live(c);
    const fx::System* sys = c.host ? c.host->fx : nullptr;
    if (!sys) return nlohmann::json();
    if (name == "fx.count.particles") return sys->particleCount();
    if (name == "fx.count.emitters") return sys->emitterCount();
    if (name == "fx.count.glows") return sys->glowCount();
    if (name == "fx.count.ribbons") return sys->ribbonCount();
    if (name == "fx.count.bolts") return sys->boltCount();
    return std::nullopt;
}

const TestModuleRegistration kAudioTests{{.name = "audio",
                                          .order = 510,
                                          .steps = {"audio-source", "audio-play", "audio-stop", "audio-select-marker",
                                                    "audio-marker-set", "audio-marker-reset"},
                                          .step = audioStep,
                                          .probe = audioProbe}};
const TestModuleRegistration kFxTests{{.name = "fx",
                                       .order = 520,
                                       .steps = {"fx-select", "fx-preview", "fx-tweak"},
                                       .step = fxStep,
                                       .probe = fxProbe}};

} // namespace ou::editor
