// The Animation panel's model (docs/animation.md): the subject (Lara, an enemy, a script object with an anim set), its
// clips (edit::AnimSubject), the timeline, the off-screen preview (Renderer::renderPreviewUi of the CPU-skinned model,
// shown from the GPU)
// or the pose on the selected script object's own meshes in the viewport (Edit mode; restored after), and Lara's live
// animation state with a per-tick transition log while the world ticks. The clips shown are the game data's with the
// project's animation edits laid over them (syncEdits; the edit operations are AnimEditor's). Test steps drive it
// (EditorTestAnim.cpp).
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include "anim/AnimOverrides.hpp"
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
    static constexpr uint64_t kPreviewSlot = 0xA41; // Renderer::renderPreviewKept slot of the preview
    std::vector<glm::mat4> bones; // the current pose's model-space bone matrices
    uint64_t renders = 0;         // previews rendered (tests)
    // FNV-1a of the preview's current pixels (tests; reads the image back, waiting for the GPU); 0 = none
    uint64_t previewHash(EditorContext& ctx) const;
    size_t posedMeshes = 0;       // viewport meshes posed now (tests)
    uint64_t instancePoses = 0;   // viewport pose uploads (tests)

    // Per frame (EditorContext::updateGameplay): advances the clock, renders the preview / poses the instance when the
    // pose changed, restores the instance when that ends.
    void update(EditorContext& ctx, double dt);
    void restoreInstance(EditorContext& ctx);

    // ---- the project's edits over the retail clips (AnimEditor.cpp) ----
    // The edit document of this subject's object, parsed (empty: none). clips() = retail + edits after syncEdits.
    const anim::ObjectAnimEdits& edits() const { return edits_; }
    size_t retailCount() const { return retailCount_; }
    bool isAdded(const edit::ClipInfo& c) const { return c.listIndex >= int(retailCount_); }       // a clip the project added
    bool isExtra(const edit::ClipInfo& c) const { return c.listIndex < 0; }                          // another DRM's (weapon, vehicle): read only
    bool isEdited(const edit::ClipInfo& c) const;                                                   // replaced or added by the project
    const edit::ClipInfo* retailClip(uint32_t animId) const;                                        // the game data's own (null: an added clip)
    uint32_t maxRetailAnimId() const;
    size_t retailPatternCount() const { return retailPatterns_.size(); }
    const anim::AnimPattern& retailPattern(size_t i) const { return retailPatterns_.at(i); }
    // Lays the project's edits for this object over the retail clips and patterns (after an edit, undo, redo, a project
    // change): keeps the selected clip, bumps editGeneration, refreshes the preview. Cheap when nothing changed.
    void syncEdits(EditorContext& ctx);
    uint64_t editGeneration = 0;
    int clipIndexOf(uint32_t animId) const; // -1 none
    std::string selectClipId(uint32_t animId);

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
    anim::ObjectAnimEdits edits_;
    size_t retailCount_ = 0;
    std::vector<anim::AnimPattern> retailPatterns_;
    std::map<uint32_t, edit::ClipInfo> retailStash_; // the retail ClipInfo of every clip an edit replaced
    std::set<uint32_t> overlaid_;                    // animIds currently replaced in data_
    std::vector<edit::ClipInfo> extras_;             // Lara's weapon / vehicle clips (other DRMs), kept after the object's own
    const void* editsProject_ = nullptr;
    uint64_t editsSeen_ = ~0ull;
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

} // namespace ou::editor
