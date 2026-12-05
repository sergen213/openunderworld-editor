#include "editor/AnimWorkbench.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

#include <imgui.h>

#include "editor/EditorContext.hpp"

namespace ou::editor {

namespace {

// The skeleton a script object's meshes are posed with in the game (script::Runtime::pose): its anim graph set's,
// else its switch / door set's.
const scene::Skeleton* objectSkeleton(const script::Object& o) {
    if (o.graph && o.graph->set && o.graph->set->skeleton && !o.graph->set->clips.empty()) return o.graph->set->skeleton.get();
    if (o.skeleton && o.clips && !o.clips->empty()) return o.skeleton.get();
    return nullptr;
}

uint64_t fnv(const std::vector<uint8_t>& bytes) {
    uint64_t h = 1469598103934665603ull;
    for (const uint8_t b : bytes) h = (h ^ b) * 1099511628211ull;
    return h;
}

} // namespace

std::vector<AnimWorkbench::Subject> AnimWorkbench::subjects(EditorContext& ctx) const {
    const game::World& w = *ctx.host->world;
    std::vector<Subject> out{{Kind::Lara, "Lara (" + w.outfit + ")", "lara", w.outfit, 0}};
    for (const auto& e : w.enemies().all())
        out.push_back({Kind::Enemy, "Enemy " + std::to_string(e->uid()) + ": " + e->type().name, e->type().name, e->type().name, e->uid()});
    for (const auto& o : ctx.scriptView().objects())
        if (objectSkeleton(o)) out.push_back({Kind::Object, o.name + " (" + std::to_string(o.uid) + ")", o.name, o.name, o.uid});
    return out;
}

std::string AnimWorkbench::select(EditorContext& ctx, const Subject& s) {
    std::unique_ptr<edit::AnimSubject> d;
    try {
        const cdc::UnfilteredReads retail; // the game data's own clips: the project's edits are laid over them (syncEdits)
        d = std::make_unique<edit::AnimSubject>(edit::loadAnimSubject(*ctx.host->bigfile, s.object, s.model));
    } catch (const std::exception& e) {
        return s.label + ": " + e.what();
    }
    std::vector<edit::ClipInfo> extras;
    if (s.kind == Kind::Lara) // her weapon / vehicle clips live in other DRMs (AnimLibrary "<object>:<clip>"), same skeleton
        for (const auto& [name, c] : ctx.host->world->anims().clips)
            if (!d->find(name)) extras.push_back({name, c.id, -1, c});
    restoreInstance(ctx);
    subject_ = s;
    data_ = std::move(d);
    retailCount_ = data_->clips.size(), retailPatterns_ = data_->patterns;
    retailStash_.clear(), overlaid_.clear(), edits_ = {}, extras_ = std::move(extras);
    editsSeen_ = ~0ull, editsProject_ = nullptr;
    syncEdits(ctx); // the project's edits for this object over the retail clips
    posed_ = data_->model;
    // The preview slot keeps the part's textures on the GPU: only those a submesh draws (Lara's outfit DRM holds 100,
    // her body uses a third of them). A new subject sends its meshes and textures once; a pose only its vertices.
    image_.release(*ctx.host->renderer, kPreviewSlot);
    std::set<uint32_t> used;
    for (const auto& m : posed_.meshes)
        for (const auto& sm : m.submeshes) used.insert(sm.textureId);
    std::erase_if(posed_.textures, [&](const scene::TextureData& t) { return !used.contains(t.id); });
    glm::vec3 lo(std::numeric_limits<float>::max()), hi(-std::numeric_limits<float>::max());
    for (const auto& m : posed_.meshes)
        for (const auto& v : m.vertices) lo = glm::min(lo, glm::vec3(v.position[0], v.position[1], v.position[2])), hi = glm::max(hi, glm::vec3(v.position[0], v.position[1], v.position[2]));
    centre_ = lo.x <= hi.x ? 0.5f * (lo + hi) : glm::vec3(0);
    radius_ = lo.x <= hi.x ? std::max(0.5f * glm::length(hi - lo), 1.0f) : 100.0f;
    clipIndex = -1;
    for (size_t i = 0; i < data_->clips.size(); ++i)
        if (data_->clips[i].clip) { clipIndex = int(i); break; }
    time = 0, playing = false, highlightBone = -1;
    previewKey_.clear();
    return "";
}

std::string AnimWorkbench::selectClip(std::string_view name) {
    if (!data_) return "no subject";
    for (size_t i = 0; i < data_->clips.size(); ++i)
        if (data_->clips[i].name == name) {
            if (!data_->clips[i].clip) return std::string(name) + ": " + data_->clips[i].error;
            clipIndex = int(i), time = 0;
            return "";
        }
    return std::string(name) + ": no such clip in " + data_->object;
}

const edit::ClipInfo* AnimWorkbench::clip() const {
    return data_ && clipIndex >= 0 && size_t(clipIndex) < data_->clips.size() ? &data_->clips[size_t(clipIndex)] : nullptr;
}

double AnimWorkbench::duration() const {
    const auto* c = clip();
    return c && c->clip ? c->clip->durationSeconds() : 0;
}

double AnimWorkbench::frameStep() const {
    const auto* c = clip();
    return c && c->clip && c->clip->timePerKey ? c->clip->timePerKey / anim::kTimeUnitsPerSecond : 1.0 / 30;
}

void AnimWorkbench::setTime(double t) {
    const double d = duration();
    if (d <= 0) return void(time = 0);
    time = loop ? std::fmod(std::fmod(t, d) + d, d) : std::clamp(t, 0.0, d);
}

std::vector<anim::LocalTransform> AnimWorkbench::pose() const {
    const scene::Skeleton* sk = data_ ? data_->skel() : nullptr;
    if (!sk) return {};
    const auto* c = clip();
    return c && c->clip ? edit::poseAt(*c->clip, *sk, time, loop, inPlace) : anim::bindPose(*sk);
}

std::string AnimWorkbench::instanceWhyNot(const EditorContext& ctx) const {
    if (!subject_) return "no subject";
    if (subject_->kind != Kind::Object) return "only script objects' own meshes can be posed in the viewport (the game poses Lara and enemies every frame)";
    if (ctx.mode != Mode::Edit) return "Play / Simulate pose the instance themselves; the viewport pose is for Edit mode";
    if (!ctx.host->objectMeshes || !ctx.host->objectMeshes->contains(subject_->uid)) return "the instance has no meshes of its own in the scene";
    return "";
}

void AnimWorkbench::update(EditorContext& ctx, double dt) {
    if (!data_) return restoreInstance(ctx);
    syncEdits(ctx); // an undo / redo / project change since the last frame
    if (playing) {
        const double d = duration();
        const double t = time + dt * speed;
        if (!loop && d > 0 && (t >= d || t <= 0)) playing = false;
        setTime(t);
    }
    const auto local = pose();
    if (const auto* sk = data_->skel()) bones = anim::worldMatrices(*sk, local);
    renderPreview(ctx, local);
    poseInstance(ctx, local);
}

void AnimWorkbench::renderPreview(EditorContext& ctx, const std::vector<anim::LocalTransform>& local) {
    char key[256];
    std::snprintf(key, sizeof key, "%s|%d|%.5f|%d|%.3f|%.3f|%.3f|%s|%llu|%llu", subject_->label.c_str(), clipIndex, time, int(inPlace), orbitYaw,
                  orbitPitch, zoom, ctx.host->rendererName.c_str(), (unsigned long long)ctx.host->sceneVersion, (unsigned long long)editGeneration);
    if ((key == previewKey_ && !image_.empty()) || posed_.meshes.empty()) return;
    // Playing: at most the clips' own 30 Hz.
    if (playing && (sincePreview_ += ImGui::GetIO().DeltaTime) < 1.0 / 30) return;
    sincePreview_ = 0;
    previewKey_ = key;
    if (!local.empty()) edit::skinModel(*data_, local, posed_);
    camera_ = {};
    camera_.yaw = glm::radians(60.0f) + orbitYaw;
    camera_.pitch = std::clamp(glm::radians(-20.0f) + orbitPitch, glm::radians(-89.0f), glm::radians(89.0f));
    const float d = radius_ / std::sin(glm::radians(camera_.verticalFovDeg) * 0.5f) * 1.05f / std::max(zoom, 0.05f);
    camera_.position = centre_ - camera_.forward() * d;
    camera_.nearZ = std::max(1.0f, d * 0.01f), camera_.farZ = d + 4 * radius_; // root motion off: room for the swing
    // drawn on the GPU and shown from there (Renderer::renderPreviewUi): no readback, no texture upload
    if (!image_.render(*ctx.host->renderer, kPreviewSlot, posed_, camera_, kPreviewSize, kPreviewSize, render::FrameOptions{})) return;
    ++renders;
}

uint64_t AnimWorkbench::previewHash(EditorContext& ctx) const {
    const render::Image img = ctx.host->renderer->readPreview(kPreviewSlot);
    return img.rgb.empty() ? 0 : fnv(img.rgb);
}

void AnimWorkbench::poseInstance(EditorContext& ctx, const std::vector<anim::LocalTransform>&) {
    if (!onInstance || !instanceWhyNot(ctx).empty()) return restoreInstance(ctx);
    const auto* c = clip();
    const script::Object* o = ctx.scriptView().find(subject_->uid);
    const scene::Skeleton* sk = o ? objectSkeleton(*o) : nullptr;
    if (!sk) return restoreInstance(ctx);
    if (instanceUid_ != subject_->uid || instanceScene_ != ctx.host->sceneVersion) restoreInstance(ctx);
    char key[128];
    std::snprintf(key, sizeof key, "%d|%d|%.5f|%d|%llu", subject_->uid, clipIndex, time, int(inPlace), (unsigned long long)editGeneration);
    if (key == instanceKey_ && !instanceMeshes_.empty()) return;
    instanceKey_ = key;
    // Sampled on the object's own skeleton (the one its scene meshes are skinned with; same model DRM as the clips).
    const auto local = c && c->clip ? edit::poseAt(*c->clip, *sk, time, loop, inPlace) : anim::bindPose(*sk);
    const auto palette = anim::skinPalette(*sk, anim::worldMatrices(*sk, local));
    const auto& meshes = ctx.host->objectMeshes->at(subject_->uid);
    for (const size_t i : meshes) {
        const auto& m = ctx.host->scene->meshes[i];
        if (!m.skin.empty() && palette.size() > 1) anim::skinVertices(m, palette, scratch_);
        else anim::skinVertices(m, {}, scratch_, palette[0]); // rigid: bone 0, as the game's ScriptedMeshes::pose
        ctx.host->renderer->updateVertices(i, scratch_);
    }
    instanceUid_ = subject_->uid, instanceScene_ = ctx.host->sceneVersion, instanceMeshes_ = meshes;
    posedMeshes = meshes.size();
    ++instancePoses;
}

void AnimWorkbench::restoreInstance(EditorContext& ctx) {
    instanceKey_.clear();
    posedMeshes = 0;
    if (instanceMeshes_.empty()) return;
    // A scene upload since replaced the vertices with the scene's own (and the game poses from there).
    if (instanceScene_ == ctx.host->sceneVersion) {
        // As the game's ScriptedMeshes::pose leaves them: the World's pose of the object, else the scene's vertices.
        const script::Runtime& rt = ctx.host->world->script();
        const script::Object* o = rt.find(instanceUid_);
        const auto palette = o ? rt.pose(*o) : std::nullopt;
        for (const size_t i : instanceMeshes_) {
            const auto& m = ctx.host->scene->meshes[i];
            if (palette && !m.skin.empty() && palette->size() > 1) anim::skinVertices(m, *palette, scratch_);
            else anim::skinVertices(m, {}, scratch_, palette ? (*palette)[0] : glm::mat4(1.0f));
            ctx.host->renderer->updateVertices(i, scratch_);
        }
    }
    instanceMeshes_.clear();
    instanceUid_ = 0;
}

void AnimWorkbench::record(const game::World& w) {
    const auto& s = w.player().state();
    const std::string state(game::stateName(s.state));
    if (logWorld_ != &w) { // a new World (Stop / reload): no transition from the old one
        logWorld_ = &w, lastState_ = state, lastClip_ = s.clip, lastSerial_ = s.clipSerial;
        return;
    }
    if (state == lastState_ && s.clip == lastClip_ && s.clipSerial == lastSerial_) return;
    log.push_back({w.ticks(), lastState_, state, lastClip_, s.clip, s.clipTime, w.laraAnim().layers()});
    if (log.size() > kLogSize) log.pop_front();
    lastState_ = state, lastClip_ = s.clip, lastSerial_ = s.clipSerial;
}

std::string AnimWorkbench::laraClipName(const game::World& w, const anim::Clip* c) const {
    if (!c) return "(bind pose)";
    for (const auto& [name, clip] : w.anims().clips)
        if (&clip == c) return name;
    return "anim " + std::to_string(c->id);
}

} // namespace ou::editor
