// Animation import and export (docs/animation.md "Import and export"): glTF 2.0 animations on a skin and BVH motion
// files are read into a neutral AnimSource, mapped onto the subject's skeleton (a BoneMap the user can adjust, with a
// report of how every bone was found) and retargeted into an anim::Clip at the clip's key rate; a clip is exported
// to glTF (the model with its skin from edit::exportGltf, plus the clip as a glTF animation on the skin's joints).
//
// Retargeting works on world-space rotation deltas: a source joint's animated world rotation relative to its rest
// world rotation is applied to the mapped bone on top of the game skeleton's bind pose (identity rotations), so rigs with
// other rest orientations still move alike. Unmapped bones follow their parent. Only the root bone (the skeleton's first,
// or the one mapped from the source's hips) gets translation: the source joint's world movement from its rest position,
// scaled by the height ratio of the two rigs. Rotations become axis-angle vectors continuous from key to key.
#pragma once

#include "edit/Gltf.hpp"
#include "scene/Assets.hpp"
#include "anim/Anim.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace ou::edit {

struct SourceJoint {
    std::string name;
    int parent = -1; // index among the joints
    glm::vec3 restPos{0};                 // rest translation relative to the parent (file units)
    glm::quat restRot{1, 0, 0, 0};        // rest rotation relative to the parent
    glm::mat4 outer{1};                   // roots: the world matrix of the nodes above (glTF armature nodes); else identity
};
struct SourceTrack { // one joint's animation; empty vectors = the rest value
    std::vector<float> tt;
    std::vector<glm::vec3> t;
    std::vector<float> rt;
    std::vector<glm::quat> r;
    bool stepT = false, stepR = false;
};
struct SourceClip {
    std::string name;
    float duration = 0; // seconds
    std::vector<SourceTrack> tracks; // per joint
};
struct AnimSource {
    std::filesystem::path file;
    std::string format; // "glTF" | "BVH"
    std::vector<SourceJoint> joints;
    std::vector<SourceClip> clips;
    std::vector<std::string> warnings;
};

// glTF / GLB animations on skin `skin` (Gltf.cpp), BVH (AnimImport.cpp). Throws std::runtime_error: malformed / no joints.
AnimSource readGltfAnimations(const std::filesystem::path& path, size_t skin = 0);
AnimSource readBvh(const std::filesystem::path& path);
AnimSource readAnimationFile(const std::filesystem::path& path); // by extension (.bvh; .gltf / .glb)

// How a skeleton's bones take their source joint (-1: the bone has none and follows its parent).
struct BoneMap {
    std::vector<int> joint;        // per skeleton bone
    std::vector<std::string> how;  // per bone: "name" | "position" | "manual" | "" (unmapped)
};
struct ImportOptions {
    ImportFrame frame;           // file units -> game units, Y-up or Z-up (the default is glTF's: Y-up metres)
    float yawDeg = 0;            // the source's facing turned about the game's vertical axis
    bool inPlace = false;        // root translation kept at the bind position horizontally
    uint16_t timePerKey = 100;   // the new clip's key rate (1/3000 s; 100 = 30 Hz)
};
// The default frame of a file: glTF Y-up metres to game units, BVH Y-up centimetres.
ImportFrame defaultFrame(const AnimSource& s);

// Names ("bone N" as edit::exportGltf writes them), then positions: bones in order take the nearest unmapped joint (under
// their parent's joint when it is mapped) after the two rigs are aligned and fitted to one height.
BoneMap autoMap(const scene::Skeleton& sk, const AnimSource& src, const ImportOptions& opt);
// One line per bone plus the source joints nothing uses; `mapped` = bones with a joint.
std::vector<std::string> mapReport(const scene::Skeleton& sk, const AnimSource& src, const BoneMap& map, size_t* mapped = nullptr);

// The clip `clip` of the source on `sk` at opt.timePerKey: keys over the source's duration, id 0. Throws std::runtime_error
// when nothing is mapped or the clip does not exist. Warnings (ignored translation tracks, scale) go to `warnings`.
anim::Clip retarget(const scene::Skeleton& sk, const AnimSource& src, size_t clip, const BoneMap& map, const ImportOptions& opt,
                    std::vector<std::string>* warnings = nullptr);

// Writes `dir`/`name`.gltf (+ .bin, textures; edit::exportGltf of `model`) and the clip as one glTF animation on the skin of
// skeleton `skeleton` (joints "bone N", game frame, as exported). Throws std::runtime_error.
ExportResult exportClipGltf(const scene::SceneData& model, int skeleton, const anim::Clip& clip, const std::string& clipName,
                            const std::filesystem::path& dir, const std::string& name);

} // namespace ou::edit
