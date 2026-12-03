#include "edit/Anim.hpp"

#include <algorithm>

#include "formats/Formats.hpp"
#include "game/ObjData.hpp"

namespace ou::edit {

const ClipInfo* AnimSubject::find(std::string_view name) const {
    const auto it = std::ranges::find(clips, name, &ClipInfo::name);
    return it == clips.end() ? nullptr : &*it;
}

AnimSubject loadAnimSubject(const cdc::BigfileSet& bf, const std::string& object, const std::string& modelObject) {
    AnimSubject s;
    s.object = object, s.modelObject = modelObject.empty() ? object : modelObject;
    const std::string path = "pc-w\\" + object + ".drm";
    auto bytes = bf.read(path);
    if (!bytes) throw cdc::FormatError(path + " is not in the bigfile");
    const cdc::Drm drm = cdc::parseDrm(std::move(*bytes));
    const auto list = anim::animList(drm);
    s.patterns = anim::animPatterns(drm);
    std::map<std::string, game::ClipEvents, std::less<>> events;
    if (const auto od = game::objData(bf, object)) events = game::clipEvents(*od);
    for (size_t i = 0; i < list.size(); ++i) {
        ClipInfo c{list[i].name, list[i].animId, int(i)};
        const auto sec = std::ranges::find_if(drm.sections, [&](const cdc::Section& x) {
            return x.type == cdc::SectionType::Animation && x.id == c.animId;
        });
        if (sec == drm.sections.end()) {
            c.error = "animation section " + std::to_string(c.animId) + " is not in " + path;
        } else {
            try {
                c.clip = anim::decodeClip(sec->data);
            } catch (const std::exception& e) {
                c.error = e.what();
            }
        }
        if (const auto e = events.find(c.name); e != events.end()) c.events = e->second.commands;
        for (size_t p = 0; p < s.patterns.size(); ++p)
            if (std::ranges::find(s.patterns[p].anims, uint16_t(i)) != s.patterns[p].anims.end()) c.patterns.push_back(p);
        s.clips.push_back(std::move(c));
    }
    s.model = formats::loadDrmScene(bf, "pc-w\\" + s.modelObject + ".drm");
    // Models only a state action swaps in (" @model ") and not yet introduced ones (" @dormant ") are not the object's
    // own look (as ou-viewer drops them); with a skinned body, the unskinned rest sits at the origin, not on a bone.
    std::erase_if(s.model.meshes, [](const scene::MeshData& m) {
        return m.indices.empty() || m.origin.find(" @dormant ") != std::string::npos || m.origin.find(" @model ") != std::string::npos;
    });
    for (const auto& m : s.model.meshes)
        if (m.skeleton >= 0 && size_t(m.skeleton) < s.model.skeletons.size() && !m.skin.empty()) { s.skeleton = m.skeleton; break; }
    if (s.skeleton >= 0) std::erase_if(s.model.meshes, [&](const scene::MeshData& m) { return m.skeleton != s.skeleton; });
    s.warnings = s.model.warnings;
    return s;
}

std::vector<anim::LocalTransform> poseAt(const anim::Clip& clip, const scene::Skeleton& sk, double seconds, bool loop, bool inPlace) {
    auto local = anim::sample(clip, sk, seconds, loop);
    if (inPlace && !local.empty()) local[0].trans = anim::bindPose(sk)[0].trans;
    return local;
}

std::vector<glm::vec3> rootMotion(const anim::Clip& clip, const scene::Skeleton& sk, int samples) {
    std::vector<glm::vec3> out;
    if (sk.bones.empty() || samples < 2) return out;
    const double d = clip.durationSeconds();
    const glm::vec3 start = anim::sample(clip, sk, 0, false)[0].trans;
    for (int i = 0; i < samples; ++i) out.push_back(anim::sample(clip, sk, d * i / (samples - 1), false)[0].trans - start);
    return out;
}

void skinModel(const AnimSubject& subject, std::span<const anim::LocalTransform> pose, scene::SceneData& posed) {
    const scene::Skeleton* sk = subject.skel();
    if (!sk || posed.meshes.size() != subject.model.meshes.size()) return;
    const auto palette = anim::skinPalette(*sk, anim::worldMatrices(*sk, pose));
    for (size_t i = 0; i < posed.meshes.size(); ++i)
        if (subject.model.meshes[i].skeleton == subject.skeleton) anim::skinVertices(subject.model.meshes[i], palette, posed.meshes[i].vertices);
}

} // namespace ou::edit
