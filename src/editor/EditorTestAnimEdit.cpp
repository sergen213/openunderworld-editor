// Editor-test steps and probes for animation editing (AnimEditor / AnimEditUi, docs/animation.md "Editing"). Every step
// is the same call the panel and the commands make; each reports a refusal as the step's failure unless "refused": true
// (then the step passes only when the operation says why it did nothing).
//   {"do": "anim-edit-mode", "on": true}
//   {"do": "anim-edit-select", "key": k, "first": a, "last": b, "bone": n}   current key / key range / bone ("clear": true drops the range)
//   {"do": "anim-edit-value", "bone": n, "channel": 0..8, "key": k, "value": x}      channel: RotX.. (axis-angle), Scale, Trans
//   {"do": "anim-edit-pose", "bone": n, "key": k, "euler": [x, y, z]} | "translation": [x, y, z]   degrees / units
//   {"do": "anim-edit-drag", "bone": n, "axis": 0..2, "degrees": d} | "move": [x, y, z]       the pose handles: begin, drag, end
//   {"do": "anim-edit-op", "op": ..., ...}   ops: insert (count) delete duplicate move (delta) scale (count) retime (count)
//        speed (units) trim reverse loop-blend (count) mirror root-scale (factor, axes) root-zero (axes) copy paste
//        paste-insert copy-clip paste-clip (name) duplicate-clip (name) rename (name) delete-clip revert-clip revert-object
//   {"do": "anim-edit-events", "events": [[command, parameter, frame], ...]}
//   {"do": "anim-edit-pattern", "index": n | "append": true, "anims": [list indices], "rate": r, "mode": m}  (append: a new pattern)
//   {"do": "anim-import", "path": file, "clip": n, "name": s, "scale": x, "yUp": b, "yaw": deg, "inPlace": b, "replace": b,
//                         "map": {"bone": joint, ...}, "apply": true}      reads (and maps) the file; "apply" imports it
//   {"do": "anim-export", "dir": d, "name": s}
// Probes: animedit.keys / .timePerKey / .speed of the selected clip, animedit.value.<bone>.<channel>.<key>,
// animedit.euler.<bone>.<key> ([x, y, z] degrees) and .<axis> (one of them), animedit.patternCount, animedit.trans.<bone>.<key>, animedit.rootDx (root X travel over the
// clip), animedit.edited / .added (clips added) / .clips, animedit.events, animedit.pattern.<i> ({anims, rate, mode}),
// animedit.published (the engine's published set has this subject's object), animedit.publishedClips, animedit.file
// (animations/<object>.json exists), animedit.fileClips, animedit.selection ([first, last]), animedit.bone,
// animedit.live.keys.<clip> / animedit.live.value.<clip>.<bone>.<channel>.<key> (the clip in the running world's Lara library:
// what she is posed with), animedit.why, animedit.import.mapped / .joints / .clips / .report, animedit.export.files / .exist.
#include <algorithm>
#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

#include "anim/AnimOverrides.hpp"
#include "editor/EditorContext.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {

namespace {
using json = nlohmann::json;
namespace ae = edit::animedit;

std::string objectOf(const EditorContext& c) {
    std::string o = c.anim.data() ? c.anim.data()->object : std::string();
    std::ranges::transform(o, o.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
    return o;
}

// The step passes when the operation did what it should, or refused as the scenario expects.
std::optional<std::string> verdict(const json& s, const std::string& err) {
    if (s.value("refused", false)) return err.empty() ? std::optional<std::string>("expected the operation to be refused") : std::optional<std::string>("");
    return err;
}

glm::vec3 vec3(const json& j) { return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()}; }

std::string op(EditorContext& c, const json& s) {
    AnimEditor& e = c.animEdit;
    const std::string o = s.value("op", "");
    if (o == "insert") return e.insertKeys(c, s.value("count", 1u));
    if (o == "delete") return e.deleteKeys(c);
    if (o == "duplicate") return e.duplicateKeys(c);
    if (o == "move") return e.moveKeys(c, s.value("delta", 1));
    if (o == "scale") return e.scaleKeys(c, s.value("count", 2u));
    if (o == "retime") return e.retime(c, s.value("count", 2u));
    if (o == "speed") return e.setSpeed(c, uint16_t(s.value("units", 100)));
    if (o == "trim") return e.trim(c);
    if (o == "reverse") return e.reverse(c);
    if (o == "loop-blend") return e.loopBlend(c, s.value("count", 4u));
    if (o == "mirror") return e.mirror(c);
    if (o == "root-scale") return e.rootMotionScale(c, s.value("factor", 1.0f), s.value("axes", 7u));
    if (o == "root-zero") return e.rootMotionZero(c, s.value("axes", 3u));
    if (o == "copy") return e.copyKeys(c);
    if (o == "paste") return e.pasteKeys(c, false);
    if (o == "paste-insert") return e.pasteKeys(c, true);
    if (o == "copy-clip") return e.copyClip(c);
    if (o == "paste-clip") return e.pasteClip(c, s.value("name", ""));
    if (o == "duplicate-clip") return e.duplicateClip(c, s.value("name", ""));
    if (o == "rename") return e.renameClip(c, s.value("name", ""));
    if (o == "delete-clip") return e.deleteClip(c);
    if (o == "revert-clip") return e.revertClip(c);
    if (o == "revert-object") return e.revertObject(c);
    return "anim-edit-op: unknown op '" + o + "'";
}

std::optional<std::string> step(EditorContext& c, const std::string& d, const json& s) {
    AnimEditor& e = c.animEdit;
    AnimWorkbench& a = c.anim;
    if (d == "anim-edit-mode") return e.editMode = s.value("on", true), std::string();
    if (d == "anim-edit-select") {
        if (s.value("clear", false)) e.clearKeys();
        if (s.contains("key")) a.playing = false, a.setTime(double(s["key"].get<uint32_t>()) * a.frameStep());
        if (s.contains("first")) e.selectKeys(s["first"].get<uint32_t>(), s.value("last", s["first"].get<uint32_t>()), s.value("add", false));
        if (s.contains("bone")) e.bone = s["bone"].get<int>();
        return std::string();
    }
    if (d == "anim-edit-value") return verdict(s, e.setValue(c, s.value("bone", 0u), s.value("channel", 0), s.value("key", 0u), s.value("value", 0.0f)));
    if (d == "anim-edit-pose") {
        if (s.contains("euler")) return verdict(s, e.setBoneEuler(c, s.value("bone", 0u), s.value("key", 0u), vec3(s["euler"])));
        return verdict(s, e.setBoneTranslation(c, s.value("bone", 0u), s.value("key", 0u), vec3(s.at("translation"))));
    }
    if (d == "anim-edit-drag") {
        e.beginDrag(c);
        const size_t bone = s.value("bone", 0u);
        std::string err = s.contains("move") ? e.dragTranslate(c, bone, vec3(s["move"])) : e.dragRotate(c, bone, s.value("axis", 0), s.value("degrees", 0.0f));
        // a second frame of the same drag: one undo step in all
        if (err.empty() && s.contains("move")) err = e.dragTranslate(c, bone, vec3(s["move"]) * 1.5f);
        if (err.empty() && !s.contains("move")) err = e.dragRotate(c, bone, s.value("axis", 0), s.value("degrees", 0.0f) * 1.5f);
        e.endDrag(c);
        return verdict(s, err);
    }
    if (d == "anim-edit-op") return verdict(s, op(c, s));
    if (d == "anim-edit-events") {
        std::vector<std::array<int, 3>> ev;
        for (const auto& r : s.at("events")) ev.push_back({r[0].get<int>(), r[1].get<int>(), r[2].get<int>()});
        return verdict(s, e.setEvents(c, ev));
    }
    if (d == "anim-edit-pattern") {
        const uint32_t i = s.value("append", false) && a.data() ? uint32_t(a.data()->patterns.size()) : s.value("index", 0u);
        anim::AnimPattern p;
        if (a.data() && i < a.data()->patterns.size()) p = a.data()->patterns[i];
        else p.nextBlend = 0xFF;
        if (const auto* ci = a.clip(); ci && !s.contains("anims") && p.anims.empty()) p.anims = {uint16_t(std::max(ci->listIndex, 0))};
        if (s.contains("anims")) p.anims = s["anims"].get<std::vector<uint16_t>>();
        p.rate = s.value("rate", p.rate == 0 ? 1.0f : p.rate), p.mode = uint8_t(s.value("mode", int(p.mode)));
        return verdict(s, e.setPattern(c, i, p));
    }
    if (d == "anim-import") {
        if (auto err = e.openImport(c, s.value("path", "")); !err.empty()) return verdict(s, err);
        auto& im = *e.import_;
        im.clip = s.value("clip", 0u), im.name = s.value("name", im.name), im.replace = s.value("replace", false);
        im.options.frame.scale = s.value("scale", im.options.frame.scale), im.options.frame.yUp = s.value("yUp", im.options.frame.yUp);
        im.options.yawDeg = s.value("yaw", 0.0f), im.options.inPlace = s.value("inPlace", false);
        if (s.contains("timePerKey")) im.options.timePerKey = uint16_t(s["timePerKey"].get<int>());
        im.map = edit::autoMap(*a.data()->skel(), im.source, im.options);
        if (s.contains("map"))
            for (const auto& [bone, joint] : s["map"].items()) {
                const size_t b = std::stoul(bone);
                if (b < im.map.joint.size()) im.map.joint[b] = joint.get<int>(), im.map.how[b] = "manual";
            }
        e.remap(c);
        return s.value("apply", false) ? verdict(s, e.applyImport(c)) : std::string();
    }
    if (d == "anim-export") return verdict(s, e.exportClip(c, s.value("dir", "export"), s.value("name", "")));
    return std::nullopt;
}

std::optional<json> probe(EditorContext& c, const std::string& n) {
    if (!n.starts_with("animedit.")) return std::nullopt;
    const AnimEditor& e = c.animEdit;
    const AnimWorkbench& a = c.anim;
    const edit::ClipInfo* ci = a.clip();
    const scene::Skeleton* sk = a.data() ? a.data()->skel() : nullptr;
    const std::string k = n.substr(9);
    if (k == "why") return c.animEdit.why(c);
    if (k == "bone") return e.bone;
    if (k == "selection") return json::array({e.range(c).first, e.range(c).second});
    if (k == "published") {
        const auto set = anim::animOverrides();
        return set && set->contains(objectOf(c));
    }
    if (k == "publishedClips") {
        const auto set = anim::animOverrides();
        return set && set->contains(objectOf(c)) ? set->at(objectOf(c)).clips.size() : size_t(0);
    }
    if (k == "file" || k == "fileClips") {
        if (!c.project) return false;
        const auto f = c.project->dir() / "animations" / (objectOf(c) + ".json");
        if (k == "file") return std::filesystem::exists(f);
        std::ifstream in(f);
        const json j = json::parse(in, nullptr, false);
        return j.is_discarded() ? size_t(0) : j.value("clips", json::array()).size();
    }
    if (k == "clips") return a.data() ? a.data()->clips.size() : size_t(0);
    if (k == "added") {
        size_t n = 0;
        if (a.data())
            for (const auto& cl : a.data()->clips) n += a.isAdded(cl);
        return n;
    }
    if (k.starts_with("import.")) {
        if (!e.import_) return nullptr;
        if (k == "import.mapped") return e.import_->mapped;
        if (k == "import.joints") return e.import_->source.joints.size();
        if (k == "import.clips") return e.import_->source.clips.size();
        if (k == "import.report") return e.import_->report;
        if (k == "import.warnings") return e.import_->warnings.size();
    }
    if (k.starts_with("live.") && c.host && c.host->world) { // the clip the running world's library holds (what Lara is posed with)
        char name[128] = {};
        unsigned seg = 0, ch = 0, key = 0;
        const auto& clips = c.host->world->anims().clips;
        if (std::sscanf(k.c_str(), "live.keys.%127s", name) == 1) {
            const auto it = clips.find(name);
            return it == clips.end() ? json(nullptr) : json(it->second.keyCount);
        }
        if (std::sscanf(k.c_str(), "live.value.%127[^.].%u.%u.%u", name, &seg, &ch, &key) == 4) {
            const auto it = clips.find(name);
            if (it == clips.end() || seg >= it->second.tracks.size() || ch >= 9 || key >= it->second.keyCount) return nullptr;
            return ae::valueAt(it->second, c.anim.data() ? c.anim.data()->skel() : nullptr, seg, int(ch), key);
        }
    }
    if (k == "patternCount") return a.data() ? a.data()->patterns.size() : size_t(0);
    if (k == "export.files") return e.exportedFiles.size();
    if (k == "export.exist") {
        size_t n = 0;
        for (const auto& f : e.exportedFiles) n += std::filesystem::exists(f);
        return n;
    }
    if (!ci || !ci->clip) return nullptr;
    const anim::Clip& cl = *ci->clip;
    if (k == "keys") return cl.keyCount;
    if (k == "timePerKey") return cl.timePerKey;
    if (k == "edited") return a.isEdited(*ci);
    if (k == "events") return ci->events.size();
    if (k.starts_with("pattern.")) {
        const size_t i = std::stoul(k.substr(8));
        if (!a.data() || i >= a.data()->patterns.size()) return nullptr;
        const auto& p = a.data()->patterns[i];
        return json{{"anims", p.anims}, {"rate", p.rate}, {"mode", p.mode}};
    }
    if (!sk) return nullptr;
    if (k == "rootDx") return ae::translationAt(cl, sk, 0, cl.keyCount - 1).x - ae::translationAt(cl, sk, 0, 0).x;
    unsigned seg = 0, ch = 0, key = 0;
    if (std::sscanf(k.c_str(), "value.%u.%u.%u", &seg, &ch, &key) == 3 && seg < cl.tracks.size() && ch < 9 && key < cl.keyCount) return ae::valueAt(cl, sk, seg, int(ch), key);
    unsigned axis = 0;
    if (std::sscanf(k.c_str(), "euler.%u.%u.%u", &seg, &key, &axis) == 3 && seg < cl.tracks.size() && key < cl.keyCount && axis < 3) return ae::eulerDeg(ae::rotationAt(cl, sk, seg, key))[int(axis)];
    if (std::sscanf(k.c_str(), "euler.%u.%u", &seg, &key) == 2 && seg < cl.tracks.size() && key < cl.keyCount) {
        const glm::vec3 v = ae::eulerDeg(ae::rotationAt(cl, sk, seg, key));
        return json::array({v.x, v.y, v.z});
    }
    if (std::sscanf(k.c_str(), "trans.%u.%u", &seg, &key) == 2 && seg < cl.tracks.size() && key < cl.keyCount) {
        const glm::vec3 v = ae::translationAt(cl, sk, seg, key);
        return json::array({v.x, v.y, v.z});
    }
    return nullptr;
}

std::string check(const std::string& d, const json& s) {
    if (d == "anim-edit-op" && !s.contains("op")) return "anim-edit-op needs \"op\"";
    if (d == "anim-import" && !s.contains("path")) return "anim-import needs \"path\"";
    if (d == "anim-edit-events" && !s.contains("events")) return "anim-edit-events needs \"events\"";
    if (d == "anim-edit-pose" && !s.contains("euler") && !s.contains("translation")) return "anim-edit-pose needs \"euler\" or \"translation\"";
    return "";
}

} // namespace

const TestModuleRegistration kAnimEditTests{{.name = "animedit",
                                             .order = 505,
                                             .steps = {"anim-edit-mode", "anim-edit-select", "anim-edit-value", "anim-edit-pose", "anim-edit-drag", "anim-edit-op",
                                                       "anim-edit-events", "anim-edit-pattern", "anim-import", "anim-export"},
                                             .step = step,
                                             .probe = probe,
                                             .check = check}};

} // namespace ou::editor
