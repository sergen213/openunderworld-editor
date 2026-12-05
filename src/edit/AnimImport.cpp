#include "edit/AnimImport.hpp"

#include "edit/AnimEdit.hpp"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace ou::edit {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

glm::quat quatOf(const glm::mat3& m) {
    glm::mat3 r = m;
    for (int c = 0; c < 3; ++c) r[c] = glm::length(r[c]) > 1e-12f ? glm::normalize(r[c]) : r[c];
    return glm::normalize(glm::quat_cast(r));
}

// The source's file frame to the game's: Y-up files turned about X (game = (x, -z, y)), then the facing turn about Z.
glm::quat frameRotation(const ImportOptions& o) {
    const glm::quat up = o.frame.yUp ? glm::angleAxis(glm::radians(90.0f), glm::vec3(1, 0, 0)) : glm::quat(1, 0, 0, 0);
    return glm::angleAxis(glm::radians(o.yawDeg), glm::vec3(0, 0, 1)) * up;
}

// A joint's world matrices at one time (animated) and at rest.
struct WorldPose {
    std::vector<glm::mat4> animated, rest;
};

glm::vec3 sampleVec(const std::vector<float>& tt, const std::vector<glm::vec3>& v, bool step, float t, glm::vec3 rest) {
    if (v.empty() || tt.empty()) return rest;
    if (t <= tt.front()) return v.front();
    if (t >= tt.back()) return v.back();
    const size_t i = size_t(std::upper_bound(tt.begin(), tt.end(), t) - tt.begin()) - 1;
    if (step) return v[i];
    const float f = (t - tt[i]) / std::max(tt[i + 1] - tt[i], 1e-9f);
    return glm::mix(v[i], v[i + 1], f);
}
glm::quat sampleQuat(const std::vector<float>& tt, const std::vector<glm::quat>& v, bool step, float t, glm::quat rest) {
    if (v.empty() || tt.empty()) return rest;
    if (t <= tt.front()) return v.front();
    if (t >= tt.back()) return v.back();
    const size_t i = size_t(std::upper_bound(tt.begin(), tt.end(), t) - tt.begin()) - 1;
    if (step) return v[i];
    return glm::slerp(v[i], v[i + 1], (t - tt[i]) / std::max(tt[i + 1] - tt[i], 1e-9f));
}

glm::mat4 trs(glm::vec3 t, glm::quat r) { return glm::translate(glm::mat4(1), t) * glm::mat4_cast(r); }

std::vector<glm::mat4> worldMatrices(const AnimSource& s, const SourceClip* c, float t) {
    std::vector<glm::mat4> w(s.joints.size());
    for (size_t j = 0; j < s.joints.size(); ++j) { // parents come before children in a skin's joint list; a stray order is fixed by recursion
        const auto& sj = s.joints[j];
        glm::vec3 pos = sj.restPos;
        glm::quat rot = sj.restRot;
        if (c && j < c->tracks.size()) {
            const auto& tr = c->tracks[j];
            pos = sampleVec(tr.tt, tr.t, tr.stepT, t, pos);
            rot = sampleQuat(tr.rt, tr.r, tr.stepR, t, rot);
        }
        const glm::mat4 parent = sj.parent >= 0 && size_t(sj.parent) < j ? w[size_t(sj.parent)] : sj.outer;
        w[j] = parent * trs(pos, rot);
    }
    return w;
}

float height(const std::vector<glm::vec3>& p) {
    if (p.empty()) return 1;
    float lo = std::numeric_limits<float>::max(), hi = -lo;
    for (const auto& v : p) lo = std::min(lo, v.z), hi = std::max(hi, v.z);
    return std::max(hi - lo, 1e-3f);
}
glm::vec3 centre(const std::vector<glm::vec3>& p) {
    if (p.empty()) return glm::vec3(0);
    glm::vec3 lo(std::numeric_limits<float>::max()), hi(-std::numeric_limits<float>::max());
    for (const auto& v : p) lo = glm::min(lo, v), hi = glm::max(hi, v);
    return 0.5f * (lo + hi);
}

// Source rest joint positions in game frame and units.
std::vector<glm::vec3> restPositions(const AnimSource& s, const ImportOptions& o) {
    const auto w = worldMatrices(s, nullptr, 0);
    const glm::quat q = frameRotation(o);
    std::vector<glm::vec3> p;
    for (const auto& m : w) p.push_back(q * (glm::vec3(m[3]) * o.frame.scale));
    return p;
}

std::optional<size_t> boneNumber(std::string name) { // "bone 12" / "bone_12" / "bone12"
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (!name.starts_with("bone")) return std::nullopt;
    size_t i = 4;
    while (i < name.size() && (name[i] == ' ' || name[i] == '_')) ++i;
    if (i >= name.size()) return std::nullopt;
    size_t n = 0;
    for (; i < name.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(name[i]))) return std::nullopt;
        n = n * 10 + size_t(name[i] - '0');
    }
    return n;
}

} // namespace

ImportFrame defaultFrame(const AnimSource& s) {
    ImportFrame f;
    f.yUp = true;
    f.scale = s.format == "BVH" ? kGameUnitsPerMetre / 100.0f : kGameUnitsPerMetre; // BVH is usually in centimetres
    return f;
}

AnimSource readAnimationFile(const fs::path& path) {
    std::string ext = path.extension().string();
    std::ranges::transform(ext, ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (ext == ".bvh") return readBvh(path);
    if (ext == ".gltf" || ext == ".glb") return readGltfAnimations(path);
    fail(path.string() + ": not a .gltf, .glb or .bvh file");
}

// ---- BVH ------------------------------------------------------------------------------------------------------------

AnimSource readBvh(const fs::path& path) {
    std::ifstream f(path);
    if (!f) fail(path.string() + ": cannot read");
    std::stringstream ss;
    ss << f.rdbuf();
    std::istringstream in(ss.str());
    AnimSource out;
    out.file = path, out.format = "BVH";
    const auto word = [&]() {
        std::string w;
        if (!(in >> w)) fail(path.string() + ": the file ends inside the hierarchy");
        return w;
    };
    if (word() != "HIERARCHY") fail(path.string() + ": not a BVH file (no HIERARCHY)");
    struct Chan {
        int joint;
        std::vector<std::string> channels;
    };
    std::vector<Chan> chans;
    std::vector<int> stack;
    int pending = -1; // the joint whose '{' comes next
    for (;;) {
        const std::string w = word();
        if (w == "MOTION") break;
        if (w == "ROOT" || w == "JOINT") {
            SourceJoint sj;
            sj.name = word();
            sj.parent = stack.empty() ? -1 : stack.back();
            out.joints.push_back(std::move(sj));
            pending = int(out.joints.size()) - 1;
        } else if (w == "End") {
            word(); // Site
            word(); // {
            std::string t;
            int depth = 1;
            while (depth > 0) {
                t = word();
                depth += t == "{" ? 1 : t == "}" ? -1 : 0;
            }
        } else if (w == "{") {
            stack.push_back(pending);
        } else if (w == "}") {
            if (stack.empty()) fail(path.string() + ": unbalanced braces");
            stack.pop_back();
        } else if (w == "OFFSET") {
            const float x = std::stof(word()), y = std::stof(word()), z = std::stof(word());
            if (!stack.empty()) out.joints[size_t(stack.back())].restPos = {x, y, z};
        } else if (w == "CHANNELS") {
            Chan c{stack.empty() ? 0 : stack.back(), {}};
            const int n = std::stoi(word());
            for (int i = 0; i < n; ++i) c.channels.push_back(word());
            chans.push_back(std::move(c));
        }
    }
    if (out.joints.empty()) fail(path.string() + ": no joints");
    if (word() != "Frames:") fail(path.string() + ": MOTION without Frames:");
    const size_t frames = size_t(std::stoul(word()));
    if (word() != "Frame" || word() != "Time:") fail(path.string() + ": MOTION without Frame Time:");
    const float dt = std::stof(word());
    if (frames == 0 || !(dt > 0)) fail(path.string() + ": no frames");
    SourceClip c;
    c.name = path.stem().string();
    c.duration = float(frames - 1) * dt;
    c.tracks.assign(out.joints.size(), {});
    for (size_t k = 0; k < frames; ++k) {
        for (const auto& ch : chans) {
            SourceTrack& tr = c.tracks[size_t(ch.joint)];
            glm::vec3 pos = out.joints[size_t(ch.joint)].restPos;
            glm::quat rot(1, 0, 0, 0);
            bool hasPos = false, hasRot = false;
            for (const auto& name : ch.channels) {
                const float v = std::stof(word());
                const char axis = name[0];
                const bool isPos = name.find("position") != std::string::npos;
                if (isPos) {
                    pos[axis == 'X' ? 0 : axis == 'Y' ? 1 : 2] = v, hasPos = true;
                } else {
                    const glm::vec3 a = axis == 'X' ? glm::vec3(1, 0, 0) : axis == 'Y' ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1);
                    rot = rot * glm::angleAxis(glm::radians(v), a); // the listed order, left to right
                    hasRot = true;
                }
            }
            const float t = float(k) * dt;
            if (hasPos) tr.tt.push_back(t), tr.t.push_back(pos);
            if (hasRot) tr.rt.push_back(t), tr.r.push_back(glm::normalize(rot));
        }
    }
    out.clips.push_back(std::move(c));
    return out;
}

// ---- mapping --------------------------------------------------------------------------------------------------------

BoneMap autoMap(const scene::Skeleton& sk, const AnimSource& src, const ImportOptions& opt) {
    const size_t nb = sk.bones.size(), nj = src.joints.size();
    BoneMap m;
    m.joint.assign(nb, -1), m.how.assign(nb, "");
    std::vector<bool> used(nj, false);
    for (size_t j = 0; j < nj; ++j)
        if (const auto n = boneNumber(src.joints[j].name); n && *n < nb && m.joint[*n] < 0) m.joint[*n] = int(j), m.how[*n] = "name", used[j] = true;
    // positions: both rigs in game frame, aligned on their bounding box centres, the source fitted to the skeleton's height
    const auto tru = anim::bindPositions(sk);
    auto srcPos = restPositions(src, opt);
    const float fit = height(tru) / height(srcPos);
    const glm::vec3 cs = centre(srcPos), ct = centre(tru);
    for (auto& p : srcPos) p = (p - cs) * fit + ct;
    const float limit = 0.2f * height(tru);
    for (size_t b = 0; b < nb; ++b) {
        if (m.joint[b] >= 0) continue;
        const int parentJoint = sk.bones[b].parent >= 0 ? m.joint[size_t(sk.bones[b].parent)] : -1;
        float best = limit;
        int pick = -1;
        for (int pass = 0; pass < 2 && pick < 0; ++pass) // first the children of the parent's joint, then any free joint
            for (size_t j = 0; j < nj; ++j) {
                if (used[j]) continue;
                if (pass == 0 && (parentJoint < 0 || src.joints[j].parent != parentJoint)) continue;
                const float d = glm::distance(srcPos[j], tru[b]);
                if (d < best) best = d, pick = int(j);
            }
        if (pick >= 0) m.joint[b] = pick, m.how[b] = "position", used[size_t(pick)] = true;
    }
    return m;
}

std::vector<std::string> mapReport(const scene::Skeleton& sk, const AnimSource& src, const BoneMap& map, size_t* mapped) {
    std::vector<std::string> lines;
    std::vector<bool> used(src.joints.size(), false);
    size_t n = 0;
    for (size_t b = 0; b < sk.bones.size(); ++b) {
        const int j = b < map.joint.size() ? map.joint[b] : -1;
        if (j >= 0 && size_t(j) < src.joints.size()) {
            used[size_t(j)] = true, ++n;
            lines.push_back("bone " + std::to_string(b) + " <- '" + src.joints[size_t(j)].name + "' (" + (b < map.how.size() && !map.how[b].empty() ? map.how[b] : "manual") + ")");
        } else {
            lines.push_back("bone " + std::to_string(b) + " has no joint: it follows its parent");
        }
    }
    for (size_t j = 0; j < used.size(); ++j)
        if (!used[j]) lines.push_back("joint '" + src.joints[j].name + "' is not used");
    if (mapped) *mapped = n;
    return lines;
}

// ---- retargeting ----------------------------------------------------------------------------------------------------

anim::Clip retarget(const scene::Skeleton& sk, const AnimSource& src, size_t clipIndex, const BoneMap& map, const ImportOptions& opt,
                    std::vector<std::string>* warnings) {
    if (clipIndex >= src.clips.size()) fail("the file has no animation " + std::to_string(clipIndex));
    const SourceClip& sc = src.clips[clipIndex];
    const size_t nb = sk.bones.size();
    if (std::ranges::none_of(map.joint, [](int j) { return j >= 0; })) fail("no bone is mapped to a joint");
    if (opt.timePerKey == 0) fail("the key rate must be positive");
    const double step = double(opt.timePerKey) / anim::kTimeUnitsPerSecond;
    const size_t keys = size_t(std::lround(double(sc.duration) / step)) + 1;
    if (keys < 2 || keys > 0x7FFF) fail("the animation would have " + std::to_string(keys) + " keys (2 .. 32767 are possible)");
    anim::Clip clip;
    clip.keyCount = uint16_t(keys), clip.timePerKey = opt.timePerKey;
    clip.tracks.resize(nb);
    const glm::quat qf = frameRotation(opt);
    // translation: the game rig's height over the source's
    auto srcRest = restPositions(src, opt);
    const auto tru = anim::bindPositions(sk);
    const float ratio = height(tru) / height(srcRest);
    const auto restW = worldMatrices(src, nullptr, 0);
    std::vector<glm::quat> restQ(src.joints.size());
    for (size_t j = 0; j < restQ.size(); ++j) restQ[j] = quatOf(glm::mat3(restW[j]));
    size_t root = 0;
    for (size_t b = 0; b < nb; ++b)
        if (sk.bones[b].parent < 0) { root = b; break; }
    // the root's translation comes from the joint mapped to the root bone (else the first mapped bone's)
    int rootJoint = map.joint.size() > root ? map.joint[root] : -1;
    std::vector<glm::vec3> prev(nb, glm::vec3(0));
    bool anyTrans = false;
    for (size_t k = 0; k < keys; ++k) {
        const float t = float(double(k) * step);
        const auto w = worldMatrices(src, &sc, t);
        std::vector<glm::quat> wt(nb); // the game bones' world rotations
        for (size_t b = 0; b < nb; ++b) {
            const int j = b < map.joint.size() ? map.joint[b] : -1;
            if (j >= 0 && size_t(j) < w.size()) {
                const glm::quat d = quatOf(glm::mat3(w[size_t(j)])) * glm::conjugate(restQ[size_t(j)]);
                wt[b] = glm::normalize(qf * d * glm::conjugate(qf));
            } else {
                wt[b] = sk.bones[b].parent >= 0 ? wt[size_t(sk.bones[b].parent)] : glm::quat(1, 0, 0, 0);
            }
            const glm::quat local = sk.bones[b].parent >= 0 ? glm::conjugate(wt[size_t(sk.bones[b].parent)]) * wt[b] : wt[b];
            const glm::vec3 v = animedit::axisAngleFromQuat(local, prev[b]);
            prev[b] = v;
            for (int i = 0; i < 3; ++i) {
                auto& tr = clip.tracks[b][size_t(i)];
                if (tr.empty()) tr.assign(keys, 0.0f);
                tr[k] = v[i];
            }
        }
        if (rootJoint >= 0) {
            const glm::vec3 now = qf * (glm::vec3(w[size_t(rootJoint)][3]) * opt.frame.scale);
            const glm::vec3 d = (now - srcRest[size_t(rootJoint)]) * ratio;
            const glm::vec3 pivot(sk.bones[root].pivot[0], sk.bones[root].pivot[1], sk.bones[root].pivot[2]);
            for (int i = 0; i < 3; ++i) {
                auto& tr = clip.tracks[root][size_t(6 + i)];
                if (tr.empty()) tr.assign(keys, pivot[i]);
                tr[k] = pivot[i] + (opt.inPlace && i < 2 ? 0.0f : d[i]);
            }
            anyTrans = true;
        }
    }
    (void)anyTrans;
    for (auto& seg : clip.tracks) // a bone that never turns keeps the default (empty) track
        for (int c = 0; c < 3; ++c)
            if (!seg[size_t(c)].empty() && std::ranges::all_of(seg[size_t(c)], [](float v) { return std::abs(v) < 1e-6f; })) seg[size_t(c)].clear();
    if (warnings) {
        if (rootJoint < 0) warnings->push_back("the root bone has no joint: no root translation");
        size_t unmapped = std::ranges::count(map.joint, -1);
        if (unmapped) warnings->push_back(std::to_string(unmapped) + " bone(s) without a joint follow their parent");
    }
    return clip;
}

// ---- export ---------------------------------------------------------------------------------------------------------

ExportResult exportClipGltf(const scene::SceneData& model, int skeleton, const anim::Clip& clip, const std::string& clipName,
                            const fs::path& dir, const std::string& name) {
    if (skeleton < 0 || size_t(skeleton) >= model.skeletons.size()) fail("the model has no skeleton to animate");
    const scene::Skeleton& sk = model.skeletons[size_t(skeleton)];
    ExportResult r = exportGltf(model, dir, name);
    const fs::path gltf = dir / (name + ".gltf");
    json j;
    {
        std::ifstream f(gltf);
        if (!f) fail(gltf.string() + ": cannot read back the export");
        j = json::parse(f);
    }
    // the skin of this skeleton: the one with its joint count (and name)
    int skin = -1;
    for (size_t i = 0; i < j["skins"].size(); ++i)
        if (j["skins"][i]["joints"].size() == sk.bones.size() && (skin < 0 || j["skins"][i].value("name", "") == sk.origin)) skin = int(i);
    if (skin < 0) fail("the exported file has no skin for the animated skeleton");
    const json joints = j["skins"][size_t(skin)]["joints"];

    std::vector<uint8_t> bin;
    const auto push = [&](const void* p, size_t n) {
        const size_t at = bin.size();
        bin.resize(at + n);
        std::memcpy(&bin[at], p, n);
        return at;
    };
    j["buffers"].push_back({{"uri", name + "_anim.bin"}, {"byteLength", 0}});
    const size_t bufferIndex = j["buffers"].size() - 1;
    const auto accessor = [&](size_t offset, size_t length, size_t count, const char* type, json minMax = nullptr) {
        j["bufferViews"].push_back({{"buffer", bufferIndex}, {"byteOffset", offset}, {"byteLength", length}});
        json a = {{"bufferView", j["bufferViews"].size() - 1}, {"componentType", 5126}, {"count", count}, {"type", type}};
        if (!minMax.is_null()) a["min"] = minMax[0], a["max"] = minMax[1];
        j["accessors"].push_back(a);
        return j["accessors"].size() - 1;
    };
    std::vector<float> times(clip.keyCount);
    for (uint32_t k = 0; k < clip.keyCount; ++k) times[k] = float(double(k) * clip.timePerKey / anim::kTimeUnitsPerSecond);
    const size_t tOff = push(times.data(), times.size() * 4);
    const size_t timeAcc = accessor(tOff, times.size() * 4, times.size(), "SCALAR", json::array({json::array({times.front()}), json::array({times.back()})}));
    json samplers = json::array(), channels = json::array();
    const auto channel = [&](size_t accessorIdx, size_t joint, const char* path) {
        samplers.push_back({{"input", timeAcc}, {"output", accessorIdx}, {"interpolation", "LINEAR"}});
        channels.push_back({{"sampler", samplers.size() - 1}, {"target", {{"node", joints[joint].get<size_t>()}, {"path", path}}}});
    };
    for (size_t b = 0; b < sk.bones.size() && b < clip.tracks.size(); ++b) {
        const auto& tr = clip.tracks[b];
        if (!tr[0].empty() || !tr[1].empty() || !tr[2].empty()) {
            std::vector<float> q(size_t(clip.keyCount) * 4);
            glm::quat last(1, 0, 0, 0);
            for (uint32_t k = 0; k < clip.keyCount; ++k) {
                glm::quat v = glm::quat_cast(anim::rotationFromVector(animedit::rotationAt(clip, &sk, b, k)));
                if (glm::dot(v, last) < 0) v = -v; // the short way between keys
                last = v;
                q[k * 4 + 0] = v.x, q[k * 4 + 1] = v.y, q[k * 4 + 2] = v.z, q[k * 4 + 3] = v.w;
            }
            const size_t off = push(q.data(), q.size() * 4);
            channel(accessor(off, q.size() * 4, clip.keyCount, "VEC4"), b, "rotation");
        }
        if (!tr[6].empty() || !tr[7].empty() || !tr[8].empty()) {
            std::vector<float> p(size_t(clip.keyCount) * 3);
            for (uint32_t k = 0; k < clip.keyCount; ++k) {
                const glm::vec3 v = animedit::translationAt(clip, &sk, b, k);
                p[k * 3 + 0] = v.x, p[k * 3 + 1] = v.y, p[k * 3 + 2] = v.z;
            }
            const size_t off = push(p.data(), p.size() * 4);
            channel(accessor(off, p.size() * 4, clip.keyCount, "VEC3"), b, "translation");
        }
        if (!tr[3].empty() || !tr[4].empty() || !tr[5].empty()) r.warnings.push_back("bone " + std::to_string(b) + ": scale channels are not exported");
    }
    if (channels.empty()) r.warnings.push_back("the clip animates nothing (every channel is at its default)");
    j["buffers"][bufferIndex]["byteLength"] = bin.size();
    j["animations"].push_back({{"name", clipName}, {"samplers", samplers}, {"channels", channels}});
    {
        std::ofstream f(gltf);
        f << j.dump(1);
        if (!f) fail(gltf.string() + ": cannot write");
    }
    {
        std::ofstream f(dir / (name + "_anim.bin"), std::ios::binary);
        f.write(reinterpret_cast<const char*>(bin.data()), std::streamsize(bin.size()));
        if (!f) fail((dir / (name + "_anim.bin")).string() + ": cannot write");
    }
    r.files.insert(r.files.begin() + 2, dir / (name + "_anim.bin"));
    return r;
}

} // namespace ou::edit
