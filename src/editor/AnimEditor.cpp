#include "editor/AnimEditor.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>

#include "editor/AnimWorkbench.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {

namespace fs = std::filesystem;
namespace ae = edit::animedit;
using nlohmann::json;

namespace {

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

glm::quat quatOf(const glm::mat4& m) {
    glm::mat3 r(m);
    for (int c = 0; c < 3; ++c) r[c] = glm::length(r[c]) > 1e-12f ? glm::normalize(r[c]) : r[c];
    return glm::normalize(glm::quat_cast(r));
}

// The pose of every segment at a key of `clip`.
std::vector<anim::LocalTransform> poseAtKey(const anim::Clip& clip, const scene::Skeleton& sk, uint32_t key) {
    std::vector<anim::LocalTransform> local(sk.bones.size());
    for (size_t s = 0; s < local.size(); ++s)
        local[s] = {ae::rotationAt(clip, &sk, s, key), {ae::valueAt(clip, &sk, s, 3, key), ae::valueAt(clip, &sk, s, 4, key), ae::valueAt(clip, &sk, s, 5, key)},
                    ae::translationAt(clip, &sk, s, key)};
    return local;
}

bool sameName(const std::vector<std::string>& names, const std::string& n) { return std::ranges::find(names, n) != names.end(); }

std::vector<std::string> clipNames(const AnimWorkbench& a) {
    std::vector<std::string> out;
    for (const auto& c : a.data()->clips) out.push_back(c.name);
    return out;
}

} // namespace

std::vector<std::array<int, 3>> eventsOf(const std::vector<anim::ClipCommand>& cmds) {
    std::vector<std::array<int, 3>> out;
    for (const auto& c : cmds) {
        const int command = c.body.size() > 5 ? int(c.body[4]) | int(c.body[5]) << 8 : c.command();
        const int parameter = c.body.size() > 7 ? int(int16_t(uint16_t(c.body[6]) | uint16_t(c.body[7]) << 8)) : 0;
        out.push_back({command, parameter, int(c.frame)});
    }
    return out;
}

std::vector<anim::ClipCommand> commandsOf(const std::vector<std::array<int, 3>>& events) {
    std::vector<anim::ClipCommand> out;
    for (const auto& e : events) {
        anim::ClipCommand c = anim::ClipCommand::make(uint16_t(std::clamp(e[2], 0, 0xFFFF)), 0);
        c.body[4] = uint8_t(e[0] & 0xFF), c.body[5] = uint8_t((e[0] >> 8) & 0xFF);
        c.body[6] = uint8_t(e[1] & 0xFF), c.body[7] = uint8_t((e[1] >> 8) & 0xFF);
        out.push_back(std::move(c));
    }
    return out;
}

// ---- AnimWorkbench: retail + the project's edits ---------------------------------------------------------------------

bool AnimWorkbench::isEdited(const edit::ClipInfo& c) const { return ae::findEdit(edits_, c.animId) != nullptr && !isExtra(c); }

const edit::ClipInfo* AnimWorkbench::retailClip(uint32_t animId) const {
    if (const auto it = retailStash_.find(animId); it != retailStash_.end()) return &it->second;
    if (!data_) return nullptr;
    for (size_t i = 0; i < retailCount_ && i < data_->clips.size(); ++i)
        if (data_->clips[i].animId == animId && data_->clips[i].listIndex >= 0 && !overlaid_.contains(animId)) return &data_->clips[i];
    return nullptr;
}

uint32_t AnimWorkbench::maxRetailAnimId() const {
    uint32_t m = 0;
    for (size_t i = 0; i < retailCount_ && data_ && i < data_->clips.size(); ++i) m = std::max(m, data_->clips[i].animId);
    return m;
}

int AnimWorkbench::clipIndexOf(uint32_t animId) const {
    if (!data_) return -1;
    for (size_t i = 0; i < data_->clips.size(); ++i)
        if (data_->clips[i].animId == animId && data_->clips[i].listIndex >= 0) return int(i);
    return -1;
}

std::string AnimWorkbench::selectClipId(uint32_t animId) {
    const int i = clipIndexOf(animId);
    if (i < 0) return "no clip with animation id " + std::to_string(animId);
    clipIndex = i, time = 0;
    return "";
}

void AnimWorkbench::syncEdits(EditorContext& ctx) {
    if (!data_) return;
    const uint64_t version = ctx.project ? ctx.project->animsVersion() : 0;
    const void* project = (ctx.project ? &*ctx.project : nullptr);
    if (version == editsSeen_ && project == editsProject_) return;
    editsSeen_ = version, editsProject_ = project;
    const std::string object = lower(data_->object);
    anim::ObjectAnimEdits e;
    if (ctx.project)
        if (const json j = ctx.project->anim(object); !j.is_null()) {
            try {
                e = ae::fromJson(j);
            } catch (const std::exception& err) {
                ctx.notify.error("animations/" + object + ".json: " + err.what());
            }
        }
    const uint32_t selected = clip() ? clip()->animId : ~0u;
    const bool selectedExtra = clip() && isExtra(*clip());
    const std::string selectedName = clip() ? clip()->name : "";
    // back to the game data, then the edits over it
    for (const uint32_t id : overlaid_)
        if (const auto it = retailStash_.find(id); it != retailStash_.end())
            for (size_t i = 0; i < retailCount_; ++i)
                if (data_->clips[i].animId == id && data_->clips[i].listIndex >= 0) data_->clips[i] = it->second;
    overlaid_.clear();
    data_->clips.resize(retailCount_);
    size_t added = 0;
    for (const auto& ce : e.clips) {
        const int idx = ce.name.empty() ? clipIndexOf(ce.animId) : -1;
        if (idx >= 0 && size_t(idx) < retailCount_) {
            auto& ci = data_->clips[size_t(idx)];
            retailStash_.try_emplace(ce.animId, ci);
            ci.clip = ce.clip, ci.error.clear();
            if (ce.commands) ci.events = eventsOf(*ce.commands);
            overlaid_.insert(ce.animId);
        } else if (!ce.name.empty()) {
            edit::ClipInfo ci{ce.name, ce.animId, int(retailCount_ + added++), ce.clip};
            if (ce.commands) ci.events = eventsOf(*ce.commands);
            data_->clips.push_back(std::move(ci));
        }
    }
    for (const auto& x : extras_)
        if (!data_->find(x.name)) data_->clips.push_back(x);
    data_->patterns = retailPatterns_;
    for (const auto& pe : e.patterns) {
        if (pe.index < data_->patterns.size()) data_->patterns[pe.index] = pe.pattern;
        else if (pe.index == data_->patterns.size()) data_->patterns.push_back(pe.pattern);
    }
    for (auto& c : data_->clips) c.patterns.clear();
    for (size_t p = 0; p < data_->patterns.size(); ++p)
        for (const uint16_t i : data_->patterns[p].anims)
            if (i < data_->clips.size() && std::ranges::find(data_->clips[i].patterns, p) == data_->clips[i].patterns.end()) data_->clips[i].patterns.push_back(p);
    edits_ = std::move(e);
    int again = selectedExtra ? -1 : clipIndexOf(selected);
    if (selectedExtra)
        for (size_t i = 0; i < data_->clips.size(); ++i)
            if (data_->clips[i].listIndex < 0 && data_->clips[i].name == selectedName) again = int(i);
    if (again < 0)
        for (size_t i = 0; i < data_->clips.size(); ++i)
            if (data_->clips[i].clip) { again = int(i); break; }
    clipIndex = again;
    if (clip() && clip()->clip) setTime(time);
    ++editGeneration;
    previewKey_.clear(), instanceKey_.clear();
}

// ---- AnimEditor: plumbing --------------------------------------------------------------------------------------------

std::string AnimEditor::why(EditorContext& c) const {
    if (auto w = c.editBlocked(); !w.empty()) return w;
    const AnimWorkbench& a = c.anim;
    if (!a.data()) return "Pick a subject in the Animation panel first.";
    const edit::ClipInfo* ci = a.clip();
    if (!ci || !ci->clip) return "No clip is selected.";
    if (a.isExtra(*ci)) return "'" + ci->name + "' belongs to another DRM (a weapon or vehicle set): edit it from its own subject.";
    return "";
}

std::string AnimEditor::objectKey(const EditorContext& c) const { return c.anim.data() ? lower(c.anim.data()->object) : std::string(); }

anim::ObjectAnimEdits AnimEditor::current(EditorContext& c) const {
    if (!c.project) return {};
    const json j = c.project->anim(objectKey(c));
    return j.is_null() ? anim::ObjectAnimEdits{} : ae::fromJson(j);
}

uint32_t AnimEditor::currentKey(const EditorContext& c) const {
    const edit::ClipInfo* ci = c.anim.clip();
    if (!ci || !ci->clip || ci->clip->keyCount == 0) return 0;
    const double step = c.anim.frameStep();
    return uint32_t(std::clamp<long>(std::lround(c.anim.time / step), 0, long(ci->clip->keyCount) - 1));
}

std::pair<uint32_t, uint32_t> AnimEditor::range(const EditorContext& c) const {
    const edit::ClipInfo* ci = c.anim.clip();
    const uint32_t last = ci && ci->clip && ci->clip->keyCount ? ci->clip->keyCount - 1 : 0;
    if (!hasRange) return {currentKey(c), currentKey(c)};
    return {std::min(selFirst, last), std::min(std::max(selFirst, selLast), last)};
}

void AnimEditor::selectKeys(uint32_t first, uint32_t last, bool add) {
    if (first > last) std::swap(first, last);
    if (add && hasRange) first = std::min(first, selFirst), last = std::max(last, selLast);
    selFirst = first, selLast = last, hasRange = true;
}

std::string AnimEditor::store(EditorContext& c, const anim::ObjectAnimEdits& e, const std::string& label, uint64_t mergeKey) {
    const std::string object = objectKey(c);
    const json doc = e.empty() ? json() : json::parse(ae::toJson(object, e));
    const auto r = c.edits->setAnimEdits(object, doc, label, mergeKey);
    if (!r.ok) return r.error;
    c.anim.syncEdits(c);
    return "";
}

std::string AnimEditor::mutate(EditorContext& c, const std::string& label, uint64_t mergeKey,
                               const std::function<std::string(anim::ClipEdit&, const scene::Skeleton*)>& fn) {
    if (auto w = why(c); !w.empty()) return w;
    AnimWorkbench& a = c.anim;
    const edit::ClipInfo& ci = *a.clip();
    anim::ObjectAnimEdits e = current(c);
    anim::ClipEdit* ce = ae::findEdit(e, ci.animId);
    if (!ce) {
        anim::ClipEdit n;
        n.animId = ci.animId, n.clip = *ci.clip, n.clip.id = ci.animId;
        e.clips.push_back(std::move(n));
        ce = &e.clips.back();
    }
    const anim::ClipEdit before = *ce;
    if (auto err = fn(*ce, a.data()->skel()); !err.empty()) return err;
    ce->clip.id = ce->animId;
    if (auto err = ae::validate(ce->clip); !err.empty()) return err;
    if (ce->clip == before.clip && ce->commands == before.commands) return "";
    return store(c, e, label + " (" + ci.name + ")", mergeKey);
}

// ---- values and poses ------------------------------------------------------------------------------------------------

std::string AnimEditor::setValue(EditorContext& c, size_t segment, int channel, uint32_t key, float value, uint64_t mergeKey) {
    return mutate(c, "Set key value", mergeKey, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::setValue(ce.clip, sk, segment, channel, key, value); });
}

std::string AnimEditor::setBoneEuler(EditorContext& c, size_t segment, uint32_t key, glm::vec3 deg, uint64_t mergeKey) {
    return mutate(c, "Set bone rotation", mergeKey, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) {
        return ae::setRotation(ce.clip, sk, segment, key, ae::fromEulerDeg(deg, ae::rotationAt(ce.clip, sk, segment, key)));
    });
}

std::string AnimEditor::setBoneTranslation(EditorContext& c, size_t segment, uint32_t key, glm::vec3 t, uint64_t mergeKey) {
    return mutate(c, "Set bone translation", mergeKey, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::setTranslation(ce.clip, sk, segment, key, t); });
}

void AnimEditor::beginDrag(EditorContext& c) {
    static uint64_t seq = 0;
    dragMerge_ = 0x414E0000ull + ++seq, dragCount_ = 0;
    dragKey_ = currentKey(c);
    c.dragActive = true;
    dragSegment_ = -1;
}

std::string AnimEditor::dragRotate(EditorContext& c, size_t segment, int axis, float degrees) {
    if (!dragMerge_) return "no drag is in progress";
    const edit::ClipInfo* ci = c.anim.clip();
    const scene::Skeleton* sk = c.anim.data() ? c.anim.data()->skel() : nullptr;
    if (!ci || !ci->clip || !sk || segment >= sk->bones.size()) return "no such bone";
    if (axis < 0 || axis > 2) return "axis 0..2";
    if (dragSegment_ != int(segment)) { // the drag's start pose of this bone
        const auto world = anim::worldMatrices(*sk, poseAtKey(*ci->clip, *sk, dragKey_));
        dragWorld_ = quatOf(world[segment]);
        const int p = sk->bones[segment].parent;
        dragParent_ = p >= 0 ? quatOf(world[size_t(p)]) : glm::quat(1, 0, 0, 0);
        dragRot_ = ae::rotationAt(*ci->clip, sk, segment, dragKey_), dragTrans_ = ae::translationAt(*ci->clip, sk, segment, dragKey_);
        dragSegment_ = int(segment);
    }
    glm::vec3 a(0);
    a[axis] = 1;
    if (!worldAxes) a = dragParent_ * a;
    const glm::quat now = glm::angleAxis(glm::radians(degrees), a) * dragWorld_;
    const glm::quat local = glm::conjugate(dragParent_) * now;
    const glm::vec3 v = ae::axisAngleFromQuat(local, dragRot_);
    ++dragCount_;
    return mutate(c, "Rotate bone", dragMerge_, [&](anim::ClipEdit& ce, const scene::Skeleton* s) { return ae::setRotation(ce.clip, s, segment, dragKey_, v); });
}

std::string AnimEditor::dragTranslate(EditorContext& c, size_t segment, glm::vec3 delta) {
    if (!dragMerge_) return "no drag is in progress";
    const edit::ClipInfo* ci = c.anim.clip();
    const scene::Skeleton* sk = c.anim.data() ? c.anim.data()->skel() : nullptr;
    if (!ci || !ci->clip || !sk || segment >= sk->bones.size()) return "no such bone";
    if (dragSegment_ != int(segment)) {
        const auto world = anim::worldMatrices(*sk, poseAtKey(*ci->clip, *sk, dragKey_));
        dragWorld_ = quatOf(world[segment]);
        const int p = sk->bones[segment].parent;
        dragParent_ = p >= 0 ? quatOf(world[size_t(p)]) : glm::quat(1, 0, 0, 0);
        dragRot_ = ae::rotationAt(*ci->clip, sk, segment, dragKey_), dragTrans_ = ae::translationAt(*ci->clip, sk, segment, dragKey_);
        dragSegment_ = int(segment);
    }
    const glm::vec3 t = dragTrans_ + glm::conjugate(dragParent_) * delta;
    ++dragCount_;
    return mutate(c, "Move bone", dragMerge_, [&](anim::ClipEdit& ce, const scene::Skeleton* s) { return ae::setTranslation(ce.clip, s, segment, dragKey_, t); });
}

void AnimEditor::endDrag(EditorContext& c) {
    if (!dragMerge_) return;
    dragMerge_ = 0, dragSegment_ = -1;
    c.dragActive = false;
    if (c.edits) c.edits->endDrag(), c.edits->flush();
}

AnimEditor::Axes AnimEditor::axesOf(EditorContext& c, size_t segment) const {
    Axes a;
    const auto& b = c.anim.bones;
    if (segment >= b.size()) return a;
    a.origin = glm::vec3(b[segment][3]);
    if (!worldAxes && c.anim.data() && c.anim.data()->skel()) {
        const int p = c.anim.data()->skel()->bones[segment].parent;
        if (p >= 0 && size_t(p) < b.size()) {
            const glm::mat3 r(b[size_t(p)]);
            a.x = glm::normalize(r[0]), a.y = glm::normalize(r[1]), a.z = glm::normalize(r[2]);
        }
    }
    return a;
}

// ---- clip operations -------------------------------------------------------------------------------------------------

std::string AnimEditor::insertKeys(EditorContext& c, uint32_t count) {
    const uint32_t at = currentKey(c);
    return mutate(c, "Insert keys", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::insertKeys(ce.clip, sk, at, count); });
}

std::string AnimEditor::deleteKeys(EditorContext& c) {
    const auto [f, l] = range(c);
    auto err = mutate(c, "Delete keys", 0, [&](anim::ClipEdit& ce, const scene::Skeleton*) { return ae::deleteKeys(ce.clip, f, l); });
    if (err.empty()) hasRange = false;
    return err;
}

std::string AnimEditor::duplicateKeys(EditorContext& c) {
    const auto [f, l] = range(c);
    auto err = mutate(c, "Duplicate keys", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::duplicateKeys(ce.clip, sk, f, l); });
    if (err.empty()) selectKeys(l + 1, l + 1 + (l - f));
    return err;
}

std::string AnimEditor::moveKeys(EditorContext& c, int delta) {
    const auto [f, l] = range(c);
    auto err = mutate(c, "Move keys", 0, [&](anim::ClipEdit& ce, const scene::Skeleton*) { return ae::moveKeys(ce.clip, f, l, delta); });
    if (err.empty()) {
        const int start = std::clamp(int(f) + delta, 0, int(c.anim.clip()->clip->keyCount) - int(l - f + 1));
        selectKeys(uint32_t(start), uint32_t(start) + (l - f));
    }
    return err;
}

std::string AnimEditor::scaleKeys(EditorContext& c, uint32_t newCount) {
    const auto [f, l] = range(c);
    auto err = mutate(c, "Scale keys in time", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::scaleKeys(ce.clip, sk, f, l, newCount); });
    if (err.empty()) selectKeys(f, f + newCount - 1);
    return err;
}

std::string AnimEditor::retime(EditorContext& c, uint32_t newCount) {
    auto err = mutate(c, "Resample clip", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::retime(ce.clip, sk, newCount); });
    if (err.empty()) hasRange = false;
    return err;
}

std::string AnimEditor::setSpeed(EditorContext& c, uint16_t timePerKey) {
    return mutate(c, "Change clip speed", 0, [&](anim::ClipEdit& ce, const scene::Skeleton*) { return ae::setSpeed(ce.clip, timePerKey); });
}

std::string AnimEditor::trim(EditorContext& c) {
    const auto [f, l] = range(c);
    auto err = mutate(c, "Trim clip", 0, [&](anim::ClipEdit& ce, const scene::Skeleton*) { return ae::trim(ce.clip, f, l); });
    if (err.empty()) hasRange = false, c.anim.time = 0;
    return err;
}

std::string AnimEditor::reverse(EditorContext& c) {
    return mutate(c, "Reverse clip", 0, [&](anim::ClipEdit& ce, const scene::Skeleton*) { return ae::reverse(ce.clip); });
}

std::string AnimEditor::loopBlend(EditorContext& c, uint32_t blendKeys) {
    return mutate(c, "Make clip loop", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::loopBlend(ce.clip, sk, blendKeys); });
}

std::string AnimEditor::mirror(EditorContext& c) {
    return mutate(c, "Mirror clip", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::mirror(ce.clip, sk); });
}

std::string AnimEditor::rootMotionScale(EditorContext& c, float factor, unsigned axes) {
    return mutate(c, "Scale root motion", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::rootMotionScale(ce.clip, sk, factor, axes); });
}

std::string AnimEditor::rootMotionZero(EditorContext& c, unsigned axes) {
    return mutate(c, "Zero root motion", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::rootMotionZero(ce.clip, sk, axes); });
}

std::string AnimEditor::copyKeys(EditorContext& c) {
    const edit::ClipInfo* ci = c.anim.clip();
    if (!ci || !ci->clip) return "No clip is selected.";
    const auto [f, l] = range(c);
    keys_ = ae::copyKeys(*ci->clip, c.anim.data() ? c.anim.data()->skel() : nullptr, f, l);
    return keys_.count ? "" : "nothing to copy";
}

std::string AnimEditor::pasteKeys(EditorContext& c, bool insert) {
    const uint32_t at = currentKey(c);
    auto err = mutate(c, insert ? "Paste keys (insert)" : "Paste keys", 0, [&](anim::ClipEdit& ce, const scene::Skeleton* sk) { return ae::pasteKeys(ce.clip, sk, keys_, at, insert); });
    if (err.empty()) selectKeys(at, at + keys_.count - 1);
    return err;
}

std::string AnimEditor::copyClip(EditorContext& c) {
    const edit::ClipInfo* ci = c.anim.clip();
    if (!c.anim.data() || !ci || !ci->clip) return "No clip is selected.";
    ClipCopy cc{*ci->clip, ci->name, std::nullopt};
    if (const auto* ce = ae::findEdit(c.anim.edits(), ci->animId); ce && ce->commands) cc.commands = ce->commands;
    else if (!ci->events.empty()) cc.commands = commandsOf(ci->events);
    clip_ = std::move(cc);
    return "";
}

std::string AnimEditor::pasteClip(EditorContext& c, const std::string& name) {
    if (!clip_) return "No clip has been copied.";
    if (auto w = c.editBlocked(); !w.empty()) return w;
    AnimWorkbench& a = c.anim;
    if (!a.data()) return "Pick a subject in the Animation panel first.";
    anim::ObjectAnimEdits e = current(c);
    anim::ClipEdit n;
    n.animId = ae::nextAnimId(e, a.maxRetailAnimId());
    if (n.animId > 0x7FFF) return "no free animation id is left for this object";
    n.name = ae::uniqueName(name.empty() ? clip_->name : name, clipNames(a));
    n.clip = clip_->clip, n.clip.id = n.animId, n.commands = clip_->commands;
    const uint32_t id = n.animId;
    e.clips.push_back(std::move(n));
    if (auto err = store(c, e, "Add clip " + e.clips.back().name, 0); !err.empty()) return err;
    return a.selectClipId(id);
}

std::string AnimEditor::duplicateClip(EditorContext& c, const std::string& name) {
    if (auto err = copyClip(c); !err.empty()) return err;
    return pasteClip(c, name);
}

std::string AnimEditor::renameClip(EditorContext& c, const std::string& name) {
    if (auto w = why(c); !w.empty()) return w;
    AnimWorkbench& a = c.anim;
    const edit::ClipInfo& ci = *a.clip();
    if (!a.isAdded(ci)) return "Only clips this project added can be renamed (the game's scripts name the retail ones).";
    if (name.empty()) return "the name is empty";
    if (name == ci.name) return "";
    if (sameName(clipNames(a), name)) return "another clip of " + a.data()->object + " is called '" + name + "'";
    anim::ObjectAnimEdits e = current(c);
    auto* ce = ae::findEdit(e, ci.animId);
    if (!ce) return "the clip is not in the project";
    const std::string old = ce->name;
    ce->name = name;
    return store(c, e, "Rename clip " + old, 0);
}

std::string AnimEditor::deleteClip(EditorContext& c) {
    if (auto w = why(c); !w.empty()) return w;
    AnimWorkbench& a = c.anim;
    const edit::ClipInfo& ci = *a.clip();
    if (!a.isAdded(ci)) return "Only clips this project added can be deleted; revert a retail clip instead.";
    anim::ObjectAnimEdits e = current(c);
    for (const auto& pe : e.patterns)
        if (std::ranges::any_of(pe.pattern.anims, [&](uint16_t i) { return i >= uint16_t(ci.listIndex); }))
            return "an edited pattern names this clip (or a clip after it): edit or revert that pattern first";
    const std::string name = ci.name;
    ae::removeEdit(e, ci.animId);
    return store(c, e, "Delete clip " + name, 0);
}

std::string AnimEditor::revertClip(EditorContext& c) {
    if (auto w = why(c); !w.empty()) return w;
    AnimWorkbench& a = c.anim;
    const edit::ClipInfo& ci = *a.clip();
    if (a.isAdded(ci)) return "This clip has no game data to go back to: delete it instead.";
    anim::ObjectAnimEdits e = current(c);
    if (!ae::findEdit(e, ci.animId)) return "The clip is the game's own already.";
    const std::string name = ci.name;
    ae::removeEdit(e, ci.animId);
    return store(c, e, "Revert clip " + name, 0);
}

std::string AnimEditor::revertObject(EditorContext& c) {
    if (auto w = c.editBlocked(); !w.empty()) return w;
    if (!c.anim.data()) return "Pick a subject in the Animation panel first.";
    if (c.anim.edits().empty()) return "Nothing is edited for " + c.anim.data()->object + ".";
    return store(c, {}, "Revert all animation edits of " + c.anim.data()->object, 0);
}

std::string AnimEditor::setEvents(EditorContext& c, std::vector<std::array<int, 3>> events) {
    for (const auto& e : events)
        if (e[2] < 0 || e[0] < 0 || e[0] > 0xFFFF) return "an event needs a frame >= 0 and a command id 0..65535";
    std::ranges::stable_sort(events, {}, [](const auto& e) { return e[2]; });
    return mutate(c, "Edit clip events", 0, [&](anim::ClipEdit& ce, const scene::Skeleton*) {
        ce.commands = commandsOf(events);
        return std::string();
    });
}

std::string AnimEditor::setPattern(EditorContext& c, uint32_t index, const anim::AnimPattern& pattern) {
    if (auto w = c.editBlocked(); !w.empty()) return w;
    AnimWorkbench& a = c.anim;
    if (!a.data()) return "Pick a subject in the Animation panel first.";
    if (index > a.data()->patterns.size()) return "pattern " + std::to_string(index) + ": patterns are appended one after the other (next: " + std::to_string(a.data()->patterns.size()) + ")";
    for (const uint16_t i : pattern.anims)
        if (i >= a.data()->clips.size() || a.isExtra(a.data()->clips[i])) return "a pattern names clips of this object's list only";
    anim::ObjectAnimEdits e = current(c);
    const bool retail = index < a.retailPatternCount();
    if (retail && a.retailPattern(index) == pattern) std::erase_if(e.patterns, [&](const anim::PatternEdit& p) { return p.index == index; });
    else if (auto it = std::ranges::find(e.patterns, index, &anim::PatternEdit::index); it != e.patterns.end()) it->pattern = pattern;
    else e.patterns.push_back({index, pattern});
    return store(c, e, "Edit pattern " + std::to_string(index), 0);
}

// ---- import / export -------------------------------------------------------------------------------------------------

std::string AnimEditor::openImport(EditorContext& c, const std::string& file) {
    const AnimWorkbench& a = c.anim;
    const scene::Skeleton* sk = a.data() ? a.data()->skel() : nullptr;
    if (!sk) return "Pick a subject with a skeleton in the Animation panel first.";
    try {
        Import im;
        im.source = edit::readAnimationFile(file);
        im.options.frame = edit::defaultFrame(im.source);
        if (const auto* ci = a.clip(); ci && ci->clip) im.options.timePerKey = ci->clip->timePerKey ? ci->clip->timePerKey : 100;
        im.map = edit::autoMap(*sk, im.source, im.options);
        im.name = fs::path(file).stem().string();
        im.warnings = im.source.warnings;
        import_ = std::move(im);
        remap(c);
    } catch (const std::exception& e) {
        import_.reset();
        return e.what();
    }
    return "";
}

void AnimEditor::remap(EditorContext& c) {
    if (!import_ || !c.anim.data() || !c.anim.data()->skel()) return;
    import_->report = edit::mapReport(*c.anim.data()->skel(), import_->source, import_->map, &import_->mapped);
}

std::string AnimEditor::applyImport(EditorContext& c) {
    if (!import_) return "No import is open.";
    if (auto w = c.editBlocked(); !w.empty()) return w;
    AnimWorkbench& a = c.anim;
    const scene::Skeleton* sk = a.data() ? a.data()->skel() : nullptr;
    if (!sk) return "Pick a subject with a skeleton in the Animation panel first.";
    anim::Clip clip;
    std::vector<std::string> warnings;
    try {
        clip = edit::retarget(*sk, import_->source, import_->clip, import_->map, import_->options, &warnings);
    } catch (const std::exception& e) {
        return e.what();
    }
    import_->warnings = import_->source.warnings;
    import_->warnings.insert(import_->warnings.end(), warnings.begin(), warnings.end());
    const std::string name = import_->name.empty() ? "imported" : import_->name;
    std::string err;
    if (import_->replace) {
        err = mutate(c, "Import animation over clip", 0, [&](anim::ClipEdit& ce, const scene::Skeleton*) {
            clip.alignPos = ce.clip.alignPos, clip.alignRot = ce.clip.alignRot;
            ce.clip = clip;
            return std::string();
        });
    } else {
        auto prior = std::move(clip_); // through the clip clipboard (the same path as paste), which the user's copy keeps
        clip_ = ClipCopy{std::move(clip), name, std::nullopt};
        err = pasteClip(c, name);
        clip_ = std::move(prior);
    }
    if (err.empty()) import_->warnings.push_back("imported " + std::to_string(import_->mapped) + " mapped bone(s)");
    return err;
}

std::string AnimEditor::exportClip(EditorContext& c, const std::string& dir, const std::string& name) {
    const AnimWorkbench& a = c.anim;
    const edit::ClipInfo* ci = a.clip();
    if (!a.data() || !ci || !ci->clip) return "No clip is selected.";
    if (a.data()->skeleton < 0) return "The subject has no skeleton.";
    try {
        fs::create_directories(dir);
        const auto r = edit::exportClipGltf(a.data()->model, a.data()->skeleton, *ci->clip, ci->name, dir, name.empty() ? ci->name : name);
        exportedFiles.clear();
        for (const auto& f : r.files) exportedFiles.push_back(f.string());
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

} // namespace ou::editor
