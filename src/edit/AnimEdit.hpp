// Animation editing (docs/animation.md "Editing"): pure operations on a decoded clip (anim::Clip: keyCount keys at a
// uniform timePerKey, tracks[segment][channel] of keyCount values or empty = default) and the project's per-object edit
// documents (animations/<object>.json, the engine's anim/AnimOverrides.hpp JSON). Nothing here touches the world; the
// editor's Commands (setAnimEdits) store the documents as undoable transactions and publish them.
//
// Every operation returns "" when done, else why nothing changed (the clip is then untouched).
// Rotations are axis-angle vectors as the clip stores them; the editing UI shows Euler degrees (eulerDeg / fromEulerDeg).
#pragma once

#include "anim/AnimOverrides.hpp"
#include "scene/Assets.hpp"

#include <glm/glm.hpp>

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>
#include <array>
#include <span>
#include <string>
#include <vector>

namespace ou::edit::animedit {

using anim::Clip;
using Channel = int; // anim::Channel as int: 0..2 rotation, 3..5 scale, 6..8 translation

inline constexpr int kChannelCount = 9;
const char* channelName(Channel c); // "rot x", ..., "trans z"

// The value a channel has where the clip leaves it empty: rotation 0, scale 1, translation = the bone's bind pivot.
float defaultValue(const scene::Skeleton* sk, size_t segment, Channel ch);
// The channel's value at `key` (default when empty); `segment` beyond the tracks reads the default too.
float valueAt(const Clip& c, const scene::Skeleton* sk, size_t segment, Channel ch, uint32_t key);
// A segment's axis-angle / translation at a key.
glm::vec3 rotationAt(const Clip& c, const scene::Skeleton* sk, size_t segment, uint32_t key);
glm::vec3 translationAt(const Clip& c, const scene::Skeleton* sk, size_t segment, uint32_t key);

// Axis-angle <-> Euler degrees (R = Rx * Ry * Rz, the Details panel's convention). fromEulerDeg keeps the axis-angle
// vector nearest to `near` (continuity across the 180 degree flip).
glm::vec3 eulerDeg(glm::vec3 axisAngle);
glm::vec3 fromEulerDeg(glm::vec3 euler, glm::vec3 near = glm::vec3(0));
// Quaternion -> axis-angle nearest to `prev` (the key before: no sudden axis flips between keys).
glm::vec3 axisAngleFromQuat(glm::quat q, glm::vec3 prev);

// A segment-wise copy of a key range (copy / paste of keys, the clipboard of the dope sheet).
struct KeyBlock {
    uint32_t count = 0;
    std::vector<std::array<std::vector<float>, kChannelCount>> tracks; // [segment][channel] count values or empty
};
KeyBlock copyKeys(const Clip& c, const scene::Skeleton* sk, uint32_t first, uint32_t last);

std::string setValue(Clip& c, const scene::Skeleton* sk, size_t segment, Channel ch, uint32_t key, float value);
std::string setRotation(Clip& c, const scene::Skeleton* sk, size_t segment, uint32_t key, glm::vec3 axisAngle);
std::string setTranslation(Clip& c, const scene::Skeleton* sk, size_t segment, uint32_t key, glm::vec3 t);
// `count` new keys after `at`, each a copy of the sampled pose at that point (the clip gets longer; same speed).
std::string insertKeys(Clip& c, const scene::Skeleton* sk, uint32_t at, uint32_t count);
std::string deleteKeys(Clip& c, uint32_t first, uint32_t last); // at least two keys stay
std::string duplicateKeys(Clip& c, const scene::Skeleton* sk, uint32_t first, uint32_t last); // the range again after it
// Keys first..last moved `delta` keys in time (the keys they pass over shift the other way; the clip keeps its length).
std::string moveKeys(Clip& c, uint32_t first, uint32_t last, int delta);
// Keys first..last stretched to `newCount` keys (linear resampling, keys before / after shift to follow).
std::string scaleKeys(Clip& c, const scene::Skeleton* sk, uint32_t first, uint32_t last, uint32_t newCount);
std::string retime(Clip& c, const scene::Skeleton* sk, uint32_t newCount); // the whole clip, same duration
std::string setSpeed(Clip& c, uint16_t timePerKey); // 1/3000 s units (100 = one 30 Hz frame)
std::string trim(Clip& c, uint32_t first, uint32_t last); // keeps first..last
std::string reverse(Clip& c);
// The last `blendKeys` keys fade onto the first key so the clip's end equals its start (a cycle).
std::string loopBlend(Clip& c, const scene::Skeleton* sk, uint32_t blendKeys);
// Left / right mirrored (anim::mirrorBones + mirrorPose per key); needs the model's skeleton.
std::string mirror(Clip& c, const scene::Skeleton* sk);
// Root segment (the skeleton's first bone) translation relative to key 0: axes mask bit 0 x, 1 y, 2 z.
std::string rootMotionScale(Clip& c, const scene::Skeleton* sk, float factor, unsigned axes);
std::string rootMotionZero(Clip& c, const scene::Skeleton* sk, unsigned axes);
// Pastes `b` at key `at`: overwriting (clip keeps its length, clipped) or inserting (clip grows).
std::string pasteKeys(Clip& c, const scene::Skeleton* sk, const KeyBlock& b, uint32_t at, bool insert);
// Anything that would make anim::encodeClip refuse (the clip's own checks): "" = valid.
std::string validate(const Clip& c);

// ---- documents ---------------------------------------------------------------------------------------------------

// The edit document of `object` as JSON text and back (anim::writeObjectAnimEdits / readObjectAnimEdits).
std::string toJson(const std::string& object, const anim::ObjectAnimEdits& e);
anim::ObjectAnimEdits fromJson(const nlohmann::json& j, std::string* object = nullptr); // throws cdc::FormatError
// The ClipEdit of `animId`, null when the clip is the retail one.
const anim::ClipEdit* findEdit(const anim::ObjectAnimEdits& e, uint32_t animId);
anim::ClipEdit* findEdit(anim::ObjectAnimEdits& e, uint32_t animId);
// Sets `edit` (replacing the clip's own); `nullopt` removes it (revert to retail / delete an added clip).
void putEdit(anim::ObjectAnimEdits& e, anim::ClipEdit edit);
void removeEdit(anim::ObjectAnimEdits& e, uint32_t animId);
// The next free animation id for an added clip of the object (above every retail and added id; ids stay <= 0x7FFF).
uint32_t nextAnimId(const anim::ObjectAnimEdits& e, uint32_t maxRetailId);
// Names unique among `taken`: `base`, then base_2, base_3 ...
std::string uniqueName(const std::string& base, const std::vector<std::string>& taken);

} // namespace ou::edit::animedit
