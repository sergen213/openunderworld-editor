// Editor-test steps and probes for the Animation panel (AnimWorkbench, docs/animation.md):
//   {"do": "anim-subject", "subject": "lara"} | {"do": "anim-subject", "uid": 123}   an enemy / script object by intro uid
//   {"do": "anim-clip", "name": "..."} | {"do": "anim-time", "seconds": 0.5} | {"do": "anim-play", "on": true}
//   {"do": "anim-set", "loop": b, "inPlace": b, "onInstance": b, "speed": x, "orbitYaw": rad, "zoom": x,
//                         "tab": "Clip" | "Root motion" | "Bones" | "Lara live", "popOut": true}
//   {"do": "anim-mark"}   remembers the preview's pixel hash for anim.previewChanged
// Probes: anim.subject (label), anim.clips, anim.clip (name), anim.time, anim.duration, anim.events, anim.patterns,
// anim.bones, anim.renders, anim.previewChanged, anim.posedMeshes, anim.instancePoses, anim.whyNot ("" = on-instance
// possible), anim.rootH (root motion's horizontal distance over the clip), anim.log, anim.log.stateChanges,
// anim.live.layers (Lara's crossfade layers now), anim.live.clip.
#include <algorithm>

#include <nlohmann/json.hpp>

#include "editor/EditorContext.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {

namespace {
uint64_t g_mark = 0;
}

static std::optional<std::string> animStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    AnimWorkbench& a = c.anim;
    if (d == "anim-subject") {
        const auto subjects = a.subjects(c);
        const auto it = s.value("subject", "") == "lara"
                            ? std::ranges::find(subjects, AnimWorkbench::Kind::Lara, &AnimWorkbench::Subject::kind)
                            : std::ranges::find(subjects, s.value("uid", 0), &AnimWorkbench::Subject::uid);
        if (it == subjects.end()) return std::string("anim-subject: no such subject (\"subject\": \"lara\" or an animated \"uid\")");
        return a.select(c, *it);
    }
    if (d == "anim-clip") return a.selectClip(s.value("name", ""));
    if (d == "anim-time") return a.playing = false, a.setTime(s.value("seconds", 0.0)), std::string();
    if (d == "anim-play") return a.playing = s.value("on", true), std::string();
    if (d == "anim-mark") return g_mark = a.lastPreviewHash, std::string();
    if (d == "anim-set") {
        a.loop = s.value("loop", a.loop), a.inPlace = s.value("inPlace", a.inPlace), a.onInstance = s.value("onInstance", a.onInstance);
        a.speed = s.value("speed", a.speed), a.orbitYaw = s.value("orbitYaw", a.orbitYaw), a.zoom = s.value("zoom", a.zoom);
        a.tab = s.value("tab", a.tab), a.popOut = s.value("popOut", false);
        if (a.onInstance) {
            if (auto why = a.instanceWhyNot(c); !why.empty()) return "anim-set onInstance: " + why;
        }
        return std::string();
    }
    return std::nullopt;
}

static std::optional<nlohmann::json> animProbe(EditorContext& c, const std::string& n) {
    if (!n.starts_with("anim.")) return std::nullopt;
    const AnimWorkbench& a = c.anim;
    const game::World& w = *c.host->world;
    if (n == "anim.log") return a.log.size();
    if (n == "anim.log.stateChanges")
        return std::ranges::count_if(a.log, [](const AnimTransition& t) { return t.fromState != t.toState; });
    if (n == "anim.live.layers") return w.laraAnim().layers();
    if (n == "anim.live.clip") return w.player().state().clip;
    if (n == "anim.renders") return a.renders;
    if (n == "anim.previewChanged") return a.lastPreviewHash != g_mark;
    if (n == "anim.posedMeshes") return a.posedMeshes;
    if (n == "anim.instancePoses") return a.instancePoses;
    if (n == "anim.whyNot") return a.instanceWhyNot(c);
    if (!a.data()) return nullptr;
    if (n == "anim.subject") return a.subject()->label;
    if (n == "anim.clips") return a.data()->clips.size();
    if (n == "anim.bones") return a.bones.size();
    if (n == "anim.time") return a.time;
    if (n == "anim.duration") return a.duration();
    const edit::ClipInfo* clip = a.clip();
    if (!clip) return nullptr;
    if (n == "anim.clip") return clip->name;
    if (n == "anim.events") return clip->events.size();
    if (n == "anim.patterns") return clip->patterns.size();
    if (n == "anim.rootH" && clip->clip && a.data()->skel()) {
        const auto r = edit::rootMotion(*clip->clip, *a.data()->skel(), 32);
        return r.empty() ? 0.0f : glm::length(glm::vec2(r.back()));
    }
    return nullptr;
}

const TestModuleRegistration kAnimTests{{.name = "anim",
                                         .order = 500,
                                         .steps = {"anim-subject", "anim-clip", "anim-time", "anim-play", "anim-set", "anim-mark"},
                                         .step = animStep,
                                         .probe = animProbe}};

} // namespace ou::editor
