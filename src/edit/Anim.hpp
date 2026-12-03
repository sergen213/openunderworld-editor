// An object's animation data for the editor's Animation panel (docs/animation.md): its animation list decoded (clips,
// command events, anim patterns), its model, and the poses / root motion of a clip. Read only: the engine has no
// override path for clips (formats::Overrides covers intros, IMF and lights), so nothing here is written back.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "anim/Anim.hpp"
#include "cdc/Cdc.hpp"
#include "scene/Assets.hpp"

namespace ou::edit {

struct ClipInfo {
    std::string name;
    uint32_t animId = 0;
    int listIndex = -1;                       // animation-list index (anim::animList); -1: added (Lara's weapon clips)
    std::optional<anim::Clip> clip;           // nullopt: not decodable (`error`)
    std::string error;
    std::vector<std::array<int, 3>> events;   // command events {command, parameter, frame} (game::clipEvents)
    std::vector<size_t> patterns;             // indices into AnimSubject::patterns naming this clip
};

struct AnimSubject {
    std::string object, modelObject;          // clips from pc-w\<object>.drm, model from pc-w\<modelObject>.drm
    std::vector<ClipInfo> clips;              // animation-list order
    std::vector<anim::AnimPattern> patterns;
    scene::SceneData model;                   // the meshes posed (skinned ones; dormant / swap-in models dropped)
    int skeleton = -1;                        // model.skeletons index the clips pose (the first skinned mesh's); -1 none
    std::vector<std::string> warnings;
    const scene::Skeleton* skel() const { return skeleton >= 0 ? &model.skeletons[size_t(skeleton)] : nullptr; }
    const ClipInfo* find(std::string_view name) const;
};

// Throws cdc::FormatError (no such DRM) / std::runtime_error.
AnimSubject loadAnimSubject(const cdc::BigfileSet& bf, const std::string& object, const std::string& modelObject = "");

// The clip's local pose at `seconds`; `inPlace`: the root segment kept at its bind (root motion removed).
std::vector<anim::LocalTransform> poseAt(const anim::Clip& clip, const scene::Skeleton& sk, double seconds, bool loop, bool inPlace);
// The root segment's translation at `samples` evenly spaced times over the clip, relative to t = 0 (model space).
std::vector<glm::vec3> rootMotion(const anim::Clip& clip, const scene::Skeleton& sk, int samples);
// Skins every mesh of `subject.model` that uses the posed skeleton to `pose` into the same mesh of `posed` (a copy of
// subject.model the caller keeps: textures are not copied again per pose); other meshes keep their vertices.
void skinModel(const AnimSubject& subject, std::span<const anim::LocalTransform> pose, scene::SceneData& posed);

} // namespace ou::edit
