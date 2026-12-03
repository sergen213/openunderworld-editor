// The Animation panel's model (docs/animation.md): the subject (Lara, an enemy, a script object with an anim set), its
// clips (edit::AnimSubject), the timeline, the off-screen preview (Renderer::renderPreview of the CPU-skinned model)
// or the pose on the selected script object's own meshes in the viewport (Edit mode; restored after), and Lara's live
// animation state with a per-tick transition log while the world ticks. Inspection only: clips are not editable (the
// engine has no override path for animation data). Test steps drive it (EditorTestAnim.cpp).
#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include "edit/Anim.hpp"
#include "editor/UiImage.hpp"
#include "render/Camera.hpp"
#include "render/Renderer.hpp"

namespace ou::game { class World; }

namespace ou::editor {

struct EditorContext;

// One change of Lara's player state or clip (a clip restart counts), seen at the end of a tick (World::onScriptTick).
struct AnimTransition {
    uint64_t tick = 0;
    std::string fromState, toState, fromClip, toClip;
    double clipTime = 0; // the new clip's time at that tick
    size_t layers = 0;   // crossfade layers then (AnimController)
};

class AnimWorkbench {
public:
    enum class Kind : uint8_t { Lara, Enemy, Object };
    struct Subject {
        Kind kind = Kind::Lara;
        std::string label, object, model; // clips from pc-w\<object>.drm, model from pc-w\<model>.drm
        int32_t uid = 0;                  // Enemy / Object: the intro uid
        bool operator==(const Subject&) const = default;
    };
    // Everything with animations in the current world: Lara, the enemies, the script objects with an anim set.
    std::vector<Subject> subjects(EditorContext& ctx) const;
    std::string select(EditorContext& ctx, const Subject& s); // "" = loaded
    std::string selectClip(std::string_view name);            // "" = selected
    const std::optional<Subject>& subject() const { return subject_; }
    const edit::AnimSubject* data() const { return data_.get(); }
    const edit::ClipInfo* clip() const;
    int clipIndex = -1;

    // Timeline.
    double time = 0;
    float speed = 1;
    bool playing = false, loop = true, inPlace = true, showBones = true;
    double duration() const;
    double frameStep() const; // one key (Clip::timePerKey), else 1/30 s
    void setTime(double t);

    // Off-screen preview and the viewport pose.
    bool onInstance = false; // pose the selected script object's own meshes in the viewport (Edit mode only)
    std::string instanceWhyNot(const EditorContext& ctx) const; // "" = possible
    float orbitYaw = 0, orbitPitch = 0, zoom = 1;
    int highlightBone = -1;
    bool popOut = false; // a request: the panel undocks into a large floating window once
    std::string tab; // a request: the panel shows this info tab ("Clip" | "Root motion" | "Bones" | "Lara live") once
    const UiImage& image() const { return image_; }
    const render::Camera& camera() const { return camera_; }
    static constexpr int kPreviewSize = 512;
    std::vector<glm::mat4> bones; // the current pose's model-space bone matrices
    uint64_t renders = 0;         // previews rendered (tests)
    uint64_t lastPreviewHash = 0; // FNV-1a of the last preview's pixels (tests)
    size_t posedMeshes = 0;       // viewport meshes posed now (tests)
    uint64_t instancePoses = 0;   // viewport pose uploads (tests)

    // Per frame (EditorContext::updateGameplay): advances the clock, renders the preview / poses the instance when the
    // pose changed, restores the instance when that ends.
    void update(EditorContext& ctx, double dt);
    void restoreInstance(EditorContext& ctx);

    // Lara's transitions, recorded every tick (World::onScriptTick), newest last; at most kLogSize.
    static constexpr size_t kLogSize = 2000;
    std::deque<AnimTransition> log;
    void record(const game::World& w);
    // Lara's clip name by pointer (AnimLibrary::clips) for the live layer table.
    std::string laraClipName(const game::World& w, const anim::Clip* c) const;

private:
    std::vector<anim::LocalTransform> pose() const;
    void renderPreview(EditorContext& ctx, const std::vector<anim::LocalTransform>& pose);
    void poseInstance(EditorContext& ctx, const std::vector<anim::LocalTransform>& pose);
    std::optional<Subject> subject_;
    std::unique_ptr<edit::AnimSubject> data_;
    scene::SceneData posed_; // data_->model with the current pose's vertices
    render::Camera camera_;
    glm::vec3 centre_{0};
    float radius_ = 1;
    UiImage image_;
    std::string previewKey_, instanceKey_;
    double sincePreview_ = 0; // seconds since the last preview while playing
    // The viewport pose in force: scene version, uid and the meshes it changed.
    uint64_t instanceScene_ = 0;
    int32_t instanceUid_ = 0;
    std::vector<size_t> instanceMeshes_;
    std::vector<scene::Vertex> scratch_;
    // record(): the last tick's state.
    std::string lastState_, lastClip_;
    uint32_t lastSerial_ = 0;
    const game::World* logWorld_ = nullptr;
};

// Editor-test steps / probes (EditorTestAnim.cpp); nullopt: not an animation step / probe.
std::optional<std::string> animStep(EditorContext& c, const std::string& d, const nlohmann::json& s);
std::optional<nlohmann::json> animProbe(EditorContext& c, const std::string& name);

} // namespace ou::editor
