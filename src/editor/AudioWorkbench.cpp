#include "editor/AudioWorkbench.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

#include <nlohmann/json.hpp>

#include "app/game/EditorHooks.hpp"
#include "app/game/Sound.hpp"
#include "audio/Audio.hpp"
#include "audio/Mixer.hpp"
#include "audio/SfxOverrides.hpp"
#include "editor/EditorContext.hpp"
#include "formats/Overrides.hpp"
#include "game/Game.hpp"

namespace ou::editor {

namespace {

void walk(const audio::Plex& p, const std::function<void(const audio::Plex&)>& f) {
    f(p);
    for (const auto& c : p.children) walk(c, f);
}

uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) { return r | g << 8 | b << 16 | uint32_t(a) << 24; }

void circle(std::vector<render::DebugLine>& out, glm::vec3 c, float r, glm::vec3 u, glm::vec3 v, uint32_t color) {
    constexpr int kSeg = 48;
    for (int i = 0; i < kSeg; ++i) {
        const float a = glm::two_pi<float>() * float(i) / kSeg, b = glm::two_pi<float>() * float(i + 1) / kSeg;
        const glm::vec3 p = c + r * (std::cos(a) * u + std::sin(a) * v), q = c + r * (std::cos(b) * u + std::sin(b) * v);
        out.push_back({{p.x, p.y, p.z}, {q.x, q.y, q.z}, color});
    }
}

void sphere(std::vector<render::DebugLine>& out, glm::vec3 c, float r, uint32_t color) {
    circle(out, c, r, {1, 0, 0}, {0, 1, 0}, color);
    circle(out, c, r, {1, 0, 0}, {0, 0, 1}, color);
    circle(out, c, r, {0, 1, 0}, {0, 0, 1}, color);
}

} // namespace

AudioWorkbench::AudioWorkbench() = default;
AudioWorkbench::~AudioWorkbench() = default;

std::vector<std::string> AudioWorkbench::sourceNames(EditorContext& ctx) const {
    std::vector<std::string> out;
    if (ctx.host && ctx.host->world)
        for (const auto& u : ctx.host->world->units()) out.push_back(u.data.name);
    out.push_back("generalbank"), out.push_back("lara");
    if (const edit::Key* k = ctx.selection.primary())
        if (const edit::Instance* in = ctx.instances.find(*k); in && !in->typeName.empty()) out.push_back(in->typeName);
    std::vector<std::string> unique;
    for (auto& s : out)
        if (std::ranges::find(unique, s) == unique.end()) unique.push_back(std::move(s));
    return unique;
}

std::string AudioWorkbench::selectSource(EditorContext& ctx, const std::string& name) {
    if (!ctx.host || !ctx.host->bigfile) return "no game data";
    std::shared_ptr<const cdc::Drm> drm;
    bool unit = false;
    if (ctx.host->world)
        for (const auto& u : ctx.host->world->units())
            if (u.data.name == name) drm = u.data.drm, unit = true;
    try {
        if (!drm) {
            auto bytes = ctx.host->bigfile->read("pc-w\\" + name + ".drm");
            if (!bytes) return "pc-w\\" + name + ".drm is not in the bigfile";
            drm = std::make_shared<const cdc::Drm>(cdc::parseDrm(std::move(*bytes)));
        }
    } catch (const std::exception& e) {
        return name + ": " + e.what();
    }
    stop(ctx);
    source_ = name, drm_ = drm;
    keep_.push_back(drm);
    bank_.add(drm);
    waves.clear(), graphs.clear();
    std::set<uint32_t> waveIds;
    for (const auto& s : drm->sections) {
        if (s.type != cdc::SectionType::Wave) continue;
        WaveRow r;
        r.id = s.id, waveIds.insert(s.id);
        try {
            const audio::Wave w = audio::parseWave(s.data);
            r.rate = w.sampleRate, r.loops = w.loopEnd > 0;
            if (!w.bank.samples.empty()) r.frames = w.bank.samples[0].numSamples, r.channels = w.bank.samples[0].channels;
            r.seconds = r.rate ? float(r.frames) / float(r.rate) : 0;
        } catch (const std::exception& e) {
            r.error = e.what();
        }
        waves.push_back(std::move(r));
    }
    // The graphs this DRM's sfxmarkers start (unit data), then its DTP sections that decode to a SoundPlex graph
    // naming one of its Waves or a stream (parsePlex alone accepts some non-sound DTPs).
    if (unit) {
        sourceMarkers_ = audio::parseSfxMarkers(*drm);
        for (size_t i = 0; i < sourceMarkers_.size(); ++i)
            for (size_t k = 0; k < sourceMarkers_[i].sounds.size(); ++k)
                graphs.push_back({"marker " + std::to_string(sourceMarkers_[i].id) + " sound " + std::to_string(k),
                                  &sourceMarkers_[i].sounds[k], int(i), 0});
    } else {
        sourceMarkers_.clear();
    }
    for (const auto& s : drm->sections) {
        if (s.type != cdc::SectionType::DtpData) continue;
        const audio::Plex* p = bank_.find(s.id);
        if (!p) continue;
        bool playable = false;
        walk(*p, [&](const audio::Plex& n) {
            playable |= (n.type == audio::PlexType::Wave && waveIds.contains(n.id)) || (n.type == audio::PlexType::Stream && !n.stream.empty());
        });
        if (playable) graphs.push_back({"DTP " + std::to_string(s.id), p, -1, s.id});
    }
    return "";
}

std::string AudioWorkbench::playWave(EditorContext& ctx, size_t row) {
    if (!ctx.host || !ctx.host->mixer) return "no mixer";
    if (row >= waves.size() || !drm_) return "no such wave";
    stop(ctx);
    for (const auto& s : drm_->sections) {
        if (s.type != cdc::SectionType::Wave || s.id != waves[row].id) continue;
        try {
            auto pcm = std::make_shared<const audio::Pcm>(audio::decodeWave(s.data));
            audio::PlayParams p;
            p.volume = volume, p.pitch = std::exp2(semitones / 12), p.loop = loop, p.bus = audio::Bus::Sfx, p.world = false;
            voice_ = ctx.host->mixer->play(std::move(pcm), p);
        } catch (const std::exception& e) {
            return "wave " + std::to_string(waves[row].id) + ": " + e.what();
        }
        nowPlaying = "wave " + std::to_string(waves[row].id);
        return voice_ ? "" : "the mixer refused the wave";
    }
    return "no such wave";
}

std::string AudioWorkbench::playGraph(EditorContext& ctx, size_t row) {
    if (!ctx.host || !ctx.host->mixer || !ctx.host->bigfile) return "no mixer";
    if (row >= graphs.size()) return "no such sound";
    stop(ctx);
    if (!player_) {
        const cdc::BigfileSet* bf = ctx.host->bigfile;
        player_ = std::make_unique<audio::SoundPlayer>(
            *ctx.host->mixer, [this](uint32_t id) { return bank_.find(id); },
            [bf](const std::string& path) -> std::shared_ptr<const audio::Mul> {
                auto d = bf->read(path + ".mul");
                return d ? std::make_shared<const audio::Mul>(audio::decodeMul(*d)) : nullptr;
            });
        for (const char* shared : {"generalbank", "lara"}) // what the unit graphs reference besides their own DRM
            if (auto bytes = bf->read(std::string("pc-w\\") + shared + ".drm")) {
                auto d = std::make_shared<const cdc::Drm>(cdc::parseDrm(std::move(*bytes)));
                bank_.add(d), keep_.push_back(d);
            }
    }
    for (const auto& d : keep_) // Wave ids the graphs play (the game's units are in the mixer already; harmless twice)
        if (std::ranges::any_of(d->sections, [&](const cdc::Section& s) { return s.type == cdc::SectionType::Wave && !ctx.host->mixer->hasSound(s.id); }))
            ctx.host->mixer->addWaves(*d);
    handle_ = player_->start(*graphs[row].plex, std::nullopt, volume, 0, semitones);
    nowPlaying = graphs[row].label;
    return handle_ ? "" : "the graph started nothing (silence, or its waves are missing)";
}

void AudioWorkbench::stop(EditorContext& ctx) {
    if (voice_ && ctx.host && ctx.host->mixer) ctx.host->mixer->stop(voice_);
    if (handle_ && player_) player_->stop(handle_, 0);
    voice_ = 0, handle_ = 0, nowPlaying.clear();
}

bool AudioWorkbench::playing(const EditorContext& ctx) const {
    return (voice_ && ctx.host && ctx.host->mixer && ctx.host->mixer->playing(voice_)) || (handle_ && player_ && player_->active(handle_));
}

void AudioWorkbench::refreshMarkers(EditorContext& ctx) {
    const game::World* w = ctx.host ? ctx.host->world : nullptr;
    const auto reg = formats::unitOverrides();
    const std::pair<uint64_t, uint64_t> key{w ? w->unitsVersion() : 0, reg ? reg->version : 0};
    if (w == markersWorld_ && key == markersOf_) return;
    markersWorld_ = w, markersOf_ = key;
    markers.clear();
    if (!w) return;
    for (const auto& u : w->units()) {
        if (!u.data.drm) continue;
        std::vector<audio::SfxMarker> list;
        try {
            list = audio::parseSfxMarkers(*u.data.drm);
        } catch (const std::exception&) {
            continue;
        }
        const auto original = list;
        if (const formats::UnitOverrides* o = reg ? reg->find(*u.data.drm) : nullptr) audio::applySfxOverrides(list, *o);
        for (size_t i = 0; i < list.size(); ++i) {
            MarkerRow r;
            r.unit = u.data.name, r.index = i, r.original = original[i].position, r.offset = u.offset;
            r.overridden = list[i].position != original[i].position ||
                           !std::ranges::equal(list[i].triggers, original[i].triggers, {}, &audio::SfxTrigger::radius, &audio::SfxTrigger::radius);
            for (const auto& s : list[i].sounds)
                walk(s, [&](const audio::Plex& n) {
                    if (n.type == audio::PlexType::Assignment && n.maxDistance > 0) r.maxDistance = n.maxDistance;
                });
            r.marker = std::move(list[i]);
            markers.push_back(std::move(r));
        }
    }
    if (selectedMarker >= int(markers.size())) selectedMarker = -1;
}

std::string AudioWorkbench::editMarker(EditorContext& ctx, size_t row, std::optional<glm::vec3> unitPosition,
                                       std::optional<std::pair<size_t, float>> radius, uint64_t mergeKey) {
    if (!ctx.edits) return "open or create a project first: sound emitter edits are project overrides";
    if (row >= markers.size()) return "no such marker";
    const MarkerRow& m = markers[row];
    if (radius && radius->first >= m.marker.triggers.size()) return "the marker has no trigger " + std::to_string(radius->first);
    nlohmann::json rec = ctx.project->document(m.unit).get(edit::Commands::kSfxSection, std::to_string(m.index));
    if (rec.is_null()) rec = {{"id", m.marker.id}, {"original", {m.original.x, m.original.y, m.original.z}}};
    if (unitPosition) rec["position"] = {unitPosition->x, unitPosition->y, unitPosition->z};
    if (radius) rec["radius"][std::to_string(radius->first)] = radius->second;
    const auto r = ctx.edits->setSfxMarker(m.unit, m.index, rec, "Edit sound emitter " + std::to_string(m.marker.id), mergeKey);
    return r.ok ? "" : r.error;
}

std::string AudioWorkbench::resetMarker(EditorContext& ctx, size_t row) {
    if (!ctx.edits) return "open or create a project first";
    if (row >= markers.size()) return "no such marker";
    const auto r = ctx.edits->setSfxMarker(markers[row].unit, markers[row].index, nullptr, "Reset sound emitter " + std::to_string(markers[row].marker.id));
    return r.ok ? "" : r.error;
}

void AudioWorkbench::lines(std::vector<render::DebugLine>& out) const {
    for (size_t i = 0; i < markers.size(); ++i) {
        const MarkerRow& m = markers[i];
        const bool sel = int(i) == selectedMarker;
        if (!showMarkers && !sel) continue;
        const glm::vec3 p = m.world();
        const float s = sel ? 120.f : 60.f;
        const uint32_t c = sel ? rgba(255, 255, 255) : m.overridden ? rgba(255, 120, 255) : rgba(80, 220, 255);
        for (int a = 0; a < 3; ++a) {
            glm::vec3 d(0);
            d[a] = s;
            out.push_back({{p.x - d.x, p.y - d.y, p.z - d.z}, {p.x + d.x, p.y + d.y, p.z + d.z}, c});
        }
        for (const auto& t : m.marker.triggers) {
            if (t.radius <= 0) continue;
            const uint32_t tc = t.condition == audio::SfxTrigger::Enter ? rgba(80, 255, 80, sel ? 255 : 140)
                                : t.condition == audio::SfxTrigger::Exit ? rgba(255, 80, 80, sel ? 255 : 140)
                                                                         : rgba(200, 200, 200, sel ? 255 : 140);
            if (sel) sphere(out, p, t.radius, tc);
            else circle(out, p, t.radius, {1, 0, 0}, {0, 1, 0}, tc);
        }
        if (sel && showSpheres) {
            sphere(out, p, audio::kSoundMinDistance, rgba(255, 230, 60));
            sphere(out, p, m.maxDistance, rgba(255, 140, 30, 160));
        }
    }
}

void AudioWorkbench::addLog(uint64_t tick, std::string what) {
    log.push_back({tick, std::move(what)});
    while (log.size() > kLogSize) log.pop_front();
}

void AudioWorkbench::record(game::World& w) {
    const auto& v = w.script().gameValues();
    if (&w != varsWorld_) {
        varsWorld_ = &w;
        for (size_t i = 0; i < vars_.size() && i < v.size(); ++i) vars_[i] = uint8_t(v[i]);
        return;
    }
    for (size_t i = 0; i < vars_.size() && i < v.size(); ++i)
        if (uint8_t(v[i]) != vars_[i]) {
            char b[64];
            std::snprintf(b, sizeof b, "music var 0x%02zX %u -> %u", i, unsigned(vars_[i]), unsigned(uint8_t(v[i])));
            addLog(w.ticks(), b), vars_[i] = uint8_t(v[i]);
        }
}

void AudioWorkbench::update(EditorContext& ctx, double dt) {
    refreshMarkers(ctx);
    if (player_) player_->update(dt);
    if (handle_ && player_ && !player_->active(handle_)) handle_ = 0;
    if (voice_ && ctx.host && ctx.host->mixer && !ctx.host->mixer->playing(voice_)) voice_ = 0;
    if (!handle_ && !voice_) nowPlaying.clear();
    if (ctx.host && ctx.host->sound && ctx.host->world) {
        auto& s = *ctx.host->sound;
        s.record = true; // GameSound notes each sound it starts (marker:, script:, slot:, anim:, voice:, ...)
        for (auto& e : s.started) addLog(ctx.host->world->ticks(), std::move(e));
        s.started.clear();
    }
}

} // namespace ou::editor
