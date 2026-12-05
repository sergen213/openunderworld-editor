#include "edit/AnimEdit.hpp"

#include <algorithm>
#include <cmath>

namespace ou::edit::animedit {

namespace {
constexpr float kPi = 3.14159265358979f;

float lerp(float a, float b, float t) { return a + (b - a) * t; }

// Makes segment/channel a full track (the default repeated) and returns it.
std::vector<float>& full(Clip& c, const scene::Skeleton* sk, size_t seg, Channel ch) {
    if (c.tracks.size() <= seg) c.tracks.resize(seg + 1);
    auto& t = c.tracks[seg][size_t(ch)];
    if (t.size() != c.keyCount) t.assign(c.keyCount, defaultValue(sk, seg, ch));
    return t;
}

// The value of a (possibly empty) track at a fractional key, clamped.
float sampleKey(const std::vector<float>& t, float def, double k) {
    if (t.empty()) return def;
    const double kk = std::clamp(k, 0.0, double(t.size() - 1));
    const size_t i = size_t(kk), j = std::min(i + 1, t.size() - 1);
    return lerp(t[i], t[j], float(kk - double(i)));
}

// Rebuilds every full track from `f(oldTrack, def) -> newTrack` and sets the new key count.
template <class F> void remap(Clip& c, const scene::Skeleton* sk, uint32_t newCount, F f) {
    for (size_t s = 0; s < c.tracks.size(); ++s)
        for (int ch = 0; ch < kChannelCount; ++ch) {
            auto& t = c.tracks[s][size_t(ch)];
            if (t.empty()) continue;
            t = f(t, defaultValue(sk, s, ch));
        }
    c.keyCount = uint16_t(newCount);
}

std::string checkRange(const Clip& c, uint32_t first, uint32_t last) {
    if (first > last || last >= c.keyCount) return "key range " + std::to_string(first) + ".." + std::to_string(last) + " is outside the clip's " + std::to_string(c.keyCount) + " keys";
    return "";
}

glm::mat3 eulerMatrix(glm::vec3 e) {
    const float ca = std::cos(e.x), sa = std::sin(e.x), cb = std::cos(e.y), sb = std::sin(e.y), cc = std::cos(e.z), sc = std::sin(e.z);
    // R = Rx * Ry * Rz; glm::mat3 is [column][row]
    glm::mat3 r;
    r[0] = {cb * cc, ca * sc + sa * sb * cc, sa * sc - ca * sb * cc};
    r[1] = {-cb * sc, ca * cc - sa * sb * sc, sa * cc + ca * sb * sc};
    r[2] = {sb, -sa * cb, ca * cb};
    return r;
}
} // namespace

const char* channelName(Channel c) {
    static const char* n[] = {"rot x", "rot y", "rot z", "scale x", "scale y", "scale z", "trans x", "trans y", "trans z"};
    return c >= 0 && c < kChannelCount ? n[c] : "?";
}

float defaultValue(const scene::Skeleton* sk, size_t segment, Channel ch) {
    if (ch >= 6) return sk && segment < sk->bones.size() ? sk->bones[segment].pivot[ch - 6] : 0.0f;
    return ch >= 3 ? 1.0f : 0.0f;
}

float valueAt(const Clip& c, const scene::Skeleton* sk, size_t segment, Channel ch, uint32_t key) {
    if (segment < c.tracks.size()) {
        const auto& t = c.tracks[segment][size_t(ch)];
        if (!t.empty()) return t[std::min<size_t>(key, t.size() - 1)];
    }
    return defaultValue(sk, segment, ch);
}

glm::vec3 rotationAt(const Clip& c, const scene::Skeleton* sk, size_t s, uint32_t k) {
    return {valueAt(c, sk, s, 0, k), valueAt(c, sk, s, 1, k), valueAt(c, sk, s, 2, k)};
}
glm::vec3 translationAt(const Clip& c, const scene::Skeleton* sk, size_t s, uint32_t k) {
    return {valueAt(c, sk, s, 6, k), valueAt(c, sk, s, 7, k), valueAt(c, sk, s, 8, k)};
}

glm::vec3 axisAngleFromQuat(glm::quat q, glm::vec3 prev) {
    q = glm::normalize(q);
    if (q.w < 0) q = -q;
    const float s = glm::length(glm::vec3(q.x, q.y, q.z));
    if (s < 1e-7f) return glm::vec3(q.x, q.y, q.z) * 2.0f;
    const glm::vec3 axis = glm::vec3(q.x, q.y, q.z) / s;
    const float angle = 2.0f * std::atan2(s, q.w); // [0, pi]
    const glm::vec3 a = axis * angle, b = axis * (angle - 2.0f * kPi); // the same rotation, the long way round
    return glm::length(a - prev) <= glm::length(b - prev) ? a : b;
}

glm::vec3 eulerDeg(glm::vec3 v) {
    const glm::mat3 m = anim::rotationFromVector(v);
    const auto R = [&](int r, int c) { return m[c][r]; };
    float a, b, c;
    b = std::asin(std::clamp(R(0, 2), -1.0f, 1.0f));
    if (std::abs(R(0, 2)) < 0.99999f) a = std::atan2(-R(1, 2), R(2, 2)), c = std::atan2(-R(0, 1), R(0, 0));
    else a = std::atan2(R(2, 1), R(1, 1)), c = 0; // gimbal lock: all of it in x
    return glm::degrees(glm::vec3(a, b, c));
}

glm::vec3 fromEulerDeg(glm::vec3 e, glm::vec3 near) {
    return axisAngleFromQuat(glm::quat_cast(eulerMatrix(glm::radians(e))), near);
}

KeyBlock copyKeys(const Clip& c, const scene::Skeleton* sk, uint32_t first, uint32_t last) {
    KeyBlock b;
    if (!checkRange(c, first, last).empty()) return b;
    b.count = last - first + 1;
    b.tracks.resize(c.tracks.size());
    for (size_t s = 0; s < c.tracks.size(); ++s)
        for (int ch = 0; ch < kChannelCount; ++ch)
            if (!c.tracks[s][size_t(ch)].empty())
                b.tracks[s][size_t(ch)].assign(c.tracks[s][size_t(ch)].begin() + first, c.tracks[s][size_t(ch)].begin() + last + 1);
    (void)sk;
    return b;
}

std::string setValue(Clip& c, const scene::Skeleton* sk, size_t segment, Channel ch, uint32_t key, float value) {
    if (ch < 0 || ch >= kChannelCount) return "no such channel";
    if (key >= c.keyCount) return "key " + std::to_string(key) + " is outside the clip";
    if (!std::isfinite(value)) return "the value is not finite";
    if (sk && segment >= sk->bones.size()) return "no such segment";
    full(c, sk, segment, ch)[key] = value;
    return "";
}

std::string setRotation(Clip& c, const scene::Skeleton* sk, size_t segment, uint32_t key, glm::vec3 v) {
    for (int i = 0; i < 3; ++i)
        if (auto why = setValue(c, sk, segment, i, key, v[i]); !why.empty()) return why;
    return "";
}
std::string setTranslation(Clip& c, const scene::Skeleton* sk, size_t segment, uint32_t key, glm::vec3 t) {
    for (int i = 0; i < 3; ++i)
        if (auto why = setValue(c, sk, segment, 6 + i, key, t[i]); !why.empty()) return why;
    return "";
}

std::string insertKeys(Clip& c, const scene::Skeleton* sk, uint32_t at, uint32_t count) {
    if (at >= c.keyCount) return "key " + std::to_string(at) + " is outside the clip";
    if (count == 0 || uint64_t(c.keyCount) + count > 0x7FFF) return "cannot insert that many keys";
    remap(c, sk, c.keyCount + count, [&](const std::vector<float>& t, float) {
        std::vector<float> o(t.begin(), t.begin() + at + 1);
        const size_t j = std::min<size_t>(at + 1, t.size() - 1);
        for (uint32_t i = 1; i <= count; ++i) o.push_back(lerp(t[at], t[j], float(i) / float(count + 1)));
        o.insert(o.end(), t.begin() + at + 1, t.end());
        return o;
    });
    return "";
}

std::string deleteKeys(Clip& c, uint32_t first, uint32_t last) {
    if (auto why = checkRange(c, first, last); !why.empty()) return why;
    if (c.keyCount - (last - first + 1) < 2) return "a clip keeps at least two keys";
    remap(c, nullptr, c.keyCount - (last - first + 1), [&](const std::vector<float>& t, float) {
        std::vector<float> o(t.begin(), t.begin() + first);
        o.insert(o.end(), t.begin() + last + 1, t.end());
        return o;
    });
    return "";
}

std::string duplicateKeys(Clip& c, const scene::Skeleton* sk, uint32_t first, uint32_t last) {
    if (auto why = checkRange(c, first, last); !why.empty()) return why;
    const uint32_t n = last - first + 1;
    if (uint64_t(c.keyCount) + n > 0x7FFF) return "the clip would get too long";
    remap(c, sk, c.keyCount + n, [&](const std::vector<float>& t, float) {
        std::vector<float> o(t.begin(), t.begin() + last + 1);
        o.insert(o.end(), t.begin() + first, t.begin() + last + 1);
        o.insert(o.end(), t.begin() + last + 1, t.end());
        return o;
    });
    return "";
}

std::string moveKeys(Clip& c, uint32_t first, uint32_t last, int delta) {
    if (auto why = checkRange(c, first, last); !why.empty()) return why;
    const int n = int(last - first + 1);
    const int start = std::clamp(int(first) + delta, 0, int(c.keyCount) - n);
    if (start == int(first)) return "the keys are already there";
    remap(c, nullptr, c.keyCount, [&](const std::vector<float>& t, float) {
        std::vector<float> rest(t.begin(), t.begin() + first);
        rest.insert(rest.end(), t.begin() + last + 1, t.end());
        std::vector<float> o(rest.begin(), rest.begin() + start);
        o.insert(o.end(), t.begin() + first, t.begin() + last + 1);
        o.insert(o.end(), rest.begin() + start, rest.end());
        return o;
    });
    return "";
}

std::string scaleKeys(Clip& c, const scene::Skeleton* sk, uint32_t first, uint32_t last, uint32_t newCount) {
    if (auto why = checkRange(c, first, last); !why.empty()) return why;
    if (newCount < 1 || uint64_t(c.keyCount) - (last - first + 1) + newCount > 0x7FFF) return "invalid key count";
    if (c.keyCount - (last - first + 1) + newCount < 2) return "a clip keeps at least two keys";
    const uint32_t old = last - first + 1;
    remap(c, sk, c.keyCount - old + newCount, [&](const std::vector<float>& t, float) {
        std::vector<float> o(t.begin(), t.begin() + first);
        for (uint32_t i = 0; i < newCount; ++i) {
            const double k = newCount > 1 ? double(first) + double(i) * double(old - 1) / double(newCount - 1) : double(first);
            o.push_back(sampleKey(t, 0, k));
        }
        o.insert(o.end(), t.begin() + last + 1, t.end());
        return o;
    });
    return "";
}

std::string retime(Clip& c, const scene::Skeleton* sk, uint32_t newCount) {
    if (c.keyCount < 2) return "the clip has fewer than two keys";
    if (newCount < 2 || newCount > 0x7FFF) return "invalid key count";
    const uint32_t old = c.keyCount;
    const double dur = double(old - 1) * c.timePerKey;
    remap(c, sk, newCount, [&](const std::vector<float>& t, float) {
        std::vector<float> o(newCount);
        for (uint32_t i = 0; i < newCount; ++i) o[i] = sampleKey(t, 0, double(i) * double(old - 1) / double(newCount - 1));
        return o;
    });
    c.timePerKey = uint16_t(std::clamp(std::lround(dur / double(newCount - 1)), 1l, 0xFFFFl));
    return "";
}

std::string setSpeed(Clip& c, uint16_t timePerKey) {
    if (timePerKey == 0) return "the time per key must be positive";
    c.timePerKey = timePerKey;
    return "";
}

std::string trim(Clip& c, uint32_t first, uint32_t last) {
    if (auto why = checkRange(c, first, last); !why.empty()) return why;
    if (last - first + 1 < 2) return "a clip keeps at least two keys";
    remap(c, nullptr, last - first + 1, [&](const std::vector<float>& t, float) { return std::vector<float>(t.begin() + first, t.begin() + last + 1); });
    return "";
}

std::string reverse(Clip& c) {
    if (c.keyCount < 2) return "the clip has fewer than two keys";
    remap(c, nullptr, c.keyCount, [&](const std::vector<float>& t, float) { return std::vector<float>(t.rbegin(), t.rend()); });
    return "";
}

std::string loopBlend(Clip& c, const scene::Skeleton* sk, uint32_t blendKeys) {
    if (blendKeys < 1 || blendKeys >= c.keyCount) return "the blend must be shorter than the clip";
    const uint32_t from = c.keyCount - blendKeys;
    for (size_t s = 0; s < c.tracks.size(); ++s)
        for (int ch = 0; ch < kChannelCount; ++ch) {
            auto& t = c.tracks[s][size_t(ch)];
            if (t.empty()) continue;
            (void)sk;
            for (uint32_t i = 0; i < blendKeys; ++i) t[from + i] = lerp(t[from + i], t[0], float(i + 1) / float(blendKeys)); // the last key = the first
        }
    return "";
}

std::string mirror(Clip& c, const scene::Skeleton* sk) {
    if (!sk) return "the model has no skeleton";
    const auto twins = anim::mirrorBones(*sk);
    const size_t n = sk->bones.size();
    for (uint32_t k = 0; k < c.keyCount; ++k) {
        std::vector<anim::LocalTransform> pose(n);
        for (size_t s = 0; s < n; ++s)
            pose[s] = {rotationAt(c, sk, s, k), {valueAt(c, sk, s, 3, k), valueAt(c, sk, s, 4, k), valueAt(c, sk, s, 5, k)}, translationAt(c, sk, s, k)};
        anim::mirrorPose(pose, twins);
        for (size_t s = 0; s < n; ++s) {
            setRotation(c, sk, s, k, pose[s].rot);
            for (int i = 0; i < 3; ++i) setValue(c, sk, s, 3 + i, k, pose[s].scale[i]);
            setTranslation(c, sk, s, k, pose[s].trans);
        }
    }
    return "";
}

std::string rootMotionScale(Clip& c, const scene::Skeleton* sk, float factor, unsigned axes) {
    if (c.tracks.empty()) return "the clip has no segments";
    if (!std::isfinite(factor)) return "the factor is not finite";
    for (int i = 0; i < 3; ++i) {
        auto& t = c.tracks[0][size_t(6 + i)];
        if (!(axes & (1u << i)) || t.empty()) continue;
        const float v0 = t[0];
        for (auto& v : t) v = v0 + (v - v0) * factor;
    }
    (void)sk;
    return "";
}

std::string rootMotionZero(Clip& c, const scene::Skeleton* sk, unsigned axes) { return rootMotionScale(c, sk, 0.0f, axes); }

std::string pasteKeys(Clip& c, const scene::Skeleton* sk, const KeyBlock& b, uint32_t at, bool insert) {
    if (b.count == 0) return "nothing copied";
    if (at > c.keyCount) return "key " + std::to_string(at) + " is outside the clip";
    const uint32_t newCount = insert ? c.keyCount + b.count : std::max<uint32_t>(c.keyCount, at + b.count);
    if (newCount > 0x7FFF) return "the clip would get too long";
    const uint32_t oldCount = c.keyCount;
    const size_t segs = std::max(c.tracks.size(), b.tracks.size());
    if (c.tracks.size() < segs) c.tracks.resize(segs);
    for (size_t s = 0; s < segs; ++s)
        for (int ch = 0; ch < kChannelCount; ++ch) {
            auto& t = c.tracks[s][size_t(ch)];
            const std::vector<float> empty;
            const auto& src = s < b.tracks.size() ? b.tracks[s][size_t(ch)] : empty;
            if (t.empty() && src.empty()) continue;
            if (t.size() != oldCount) t.assign(oldCount, defaultValue(sk, s, ch));
            std::vector<float> piece(b.count, defaultValue(sk, s, ch));
            if (!src.empty()) piece = src;
            else if (s < c.tracks.size() && !t.empty()) std::ranges::fill(piece, t[std::min<size_t>(at, t.size() - 1)]);
            if (insert) t.insert(t.begin() + at, piece.begin(), piece.end());
            else {
                t.resize(newCount, t.back());
                std::ranges::copy(piece, t.begin() + at);
            }
        }
    c.keyCount = uint16_t(newCount);
    return "";
}

std::string validate(const Clip& c) {
    if (c.keyCount == 0) return "the clip has no keys";
    if (c.timePerKey == 0) return "the time per key is zero";
    for (const auto& seg : c.tracks)
        for (const auto& t : seg) {
            if (!t.empty() && t.size() != c.keyCount) return "a track is not keyCount long";
            for (const float v : t)
                if (!std::isfinite(v)) return "a value is not finite";
        }
    return "";
}

// ---- documents ---------------------------------------------------------------------------------------------------

std::string toJson(const std::string& object, const anim::ObjectAnimEdits& e) { return anim::writeObjectAnimEdits(object, e); }

anim::ObjectAnimEdits fromJson(const nlohmann::json& j, std::string* object) { return anim::readObjectAnimEdits(j.dump(), object); }

const anim::ClipEdit* findEdit(const anim::ObjectAnimEdits& e, uint32_t id) {
    const auto it = std::ranges::find(e.clips, id, &anim::ClipEdit::animId);
    return it == e.clips.end() ? nullptr : &*it;
}
anim::ClipEdit* findEdit(anim::ObjectAnimEdits& e, uint32_t id) {
    const auto it = std::ranges::find(e.clips, id, &anim::ClipEdit::animId);
    return it == e.clips.end() ? nullptr : &*it;
}
void putEdit(anim::ObjectAnimEdits& e, anim::ClipEdit edit) {
    edit.clip.id = edit.animId;
    if (auto* x = findEdit(e, edit.animId)) *x = std::move(edit);
    else e.clips.push_back(std::move(edit));
}
void removeEdit(anim::ObjectAnimEdits& e, uint32_t id) { std::erase_if(e.clips, [&](const anim::ClipEdit& c) { return c.animId == id; }); }

uint32_t nextAnimId(const anim::ObjectAnimEdits& e, uint32_t maxRetailId) {
    uint32_t id = std::max<uint32_t>(maxRetailId + 1, 30000);
    for (const auto& c : e.clips) id = std::max(id, c.animId + 1);
    return id;
}

std::string uniqueName(const std::string& base, const std::vector<std::string>& taken) {
    if (std::ranges::find(taken, base) == taken.end()) return base;
    for (int i = 2;; ++i) {
        const std::string n = base + "_" + std::to_string(i);
        if (std::ranges::find(taken, n) == taken.end()) return n;
    }
}

} // namespace ou::edit::animedit
