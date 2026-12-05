// The Animation panel's editing model (docs/animation.md "Editing"): the key / bone selection, the clipboards and every
// edit operation on the selected clip. Each operation reads the clip as the panel shows it (retail + the project's edits),
// changes a copy, and stores the result as ONE undoable project edit (Commands::setAnimEdits: the object's
// animations/<object>.json document, published at once; the world re-reads its clips: Lara, enemies and script objects
// play it). The panel, the registered commands and the editor tests (EditorTestAnimEdit.cpp) all call these.
//
// Every operation returns "" when done, else why nothing changed.
#pragma once

#include "edit/AnimEdit.hpp"
#include "edit/AnimImport.hpp"

#include <glm/glm.hpp>

#include <array>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ou::editor {

struct EditorContext;
class CommandRegistry;

class AnimEditor {
public:
    // ---- what the panel shows ----
    bool editMode = false; // the panel's Edit mode (dope sheet, curves, pose handles)
    uint32_t selFirst = 0, selLast = 0; // the selected key range
    bool hasRange = false;              // false: just the current key
    int bone = -1;                      // the selected segment (bone): its curves, the pose handles
    std::set<std::pair<int, int>> rows; // dope sheet rows (segment, channel) the key selection covers; empty: every channel
    enum class Handle : uint8_t { None, Rotate, Translate } handle = Handle::Rotate;
    bool worldAxes = true;              // the handles' axes: model space (true) or the bone's parent
    bool onion = false;                 // the previous / next key as ghost bones in the preview
    int onionBefore = 1, onionAfter = 1; // keys away

    // ---- queries ----
    // "" = the selected clip can be edited now, else why not (no project, not Edit mode, a weapon / vehicle clip ...).
    std::string why(EditorContext& c) const;
    uint32_t currentKey(const EditorContext& c) const; // the timeline's key (rounded)
    std::pair<uint32_t, uint32_t> range(const EditorContext& c) const; // the selection, else the current key; clamped to the clip
    void selectKeys(uint32_t first, uint32_t last, bool add = false);
    void clearKeys() { hasRange = false, rows.clear(); }

    // ---- key values ----
    std::string setValue(EditorContext& c, size_t segment, int channel, uint32_t key, float value, uint64_t mergeKey = 0);
    // The bone's pose at `key` as Euler degrees (rotation) / translation; the same edit the pose handles make.
    std::string setBoneEuler(EditorContext& c, size_t segment, uint32_t key, glm::vec3 eulerDeg, uint64_t mergeKey = 0);
    std::string setBoneTranslation(EditorContext& c, size_t segment, uint32_t key, glm::vec3 t, uint64_t mergeKey = 0);
    // The pose handles: the bone's world rotation turned by `degrees` about the model / parent axis `axis` (0..2) from the
    // pose it had when the drag began (beginDrag), or its translation moved by `delta` (model axes). A drag is one undo step.
    void beginDrag(EditorContext& c);
    std::string dragRotate(EditorContext& c, size_t segment, int axis, float degrees);
    std::string dragTranslate(EditorContext& c, size_t segment, glm::vec3 delta);
    void endDrag(EditorContext& c);
    bool dragging() const { return dragMerge_ != 0; }
    uint64_t dragKey() const { return dragMerge_; } // the merge key a value field edit passes while it is being dragged

    // ---- the clip ----
    std::string insertKeys(EditorContext& c, uint32_t count = 1);          // after the current key
    std::string deleteKeys(EditorContext& c);                              // the selection
    std::string duplicateKeys(EditorContext& c);                           // the selection again after itself
    std::string moveKeys(EditorContext& c, int delta);                     // the selection `delta` keys in time
    std::string scaleKeys(EditorContext& c, uint32_t newCount);            // the selection stretched to newCount keys
    std::string retime(EditorContext& c, uint32_t newCount);               // the whole clip, same duration
    std::string setSpeed(EditorContext& c, uint16_t timePerKey);
    std::string trim(EditorContext& c);                                    // keeps the selection
    std::string reverse(EditorContext& c);
    std::string loopBlend(EditorContext& c, uint32_t blendKeys);
    std::string mirror(EditorContext& c);
    std::string rootMotionScale(EditorContext& c, float factor, unsigned axes = 7);
    std::string rootMotionZero(EditorContext& c, unsigned axes = 3);       // horizontal by default
    std::string copyKeys(EditorContext& c);                                // to the key clipboard (no edit)
    std::string pasteKeys(EditorContext& c, bool insert);                  // at the current key
    bool hasKeyClipboard() const { return keys_.count != 0; }
    std::string copyClip(EditorContext& c);                                // to the clip clipboard (no edit)
    std::string pasteClip(EditorContext& c, const std::string& name);      // a new clip of the copied one
    bool hasClipClipboard() const { return clip_.has_value(); }
    std::string duplicateClip(EditorContext& c, const std::string& name);  // a new clip, a copy of the selected one
    std::string renameClip(EditorContext& c, const std::string& name);     // added clips only
    std::string deleteClip(EditorContext& c);                              // added clips only (selected clip moves on)
    std::string revertClip(EditorContext& c);                              // back to the game data's clip
    std::string revertObject(EditorContext& c);                            // every edit of the subject's object
    // The clip's command events {command, parameter, frame} replaced as given.
    std::string setEvents(EditorContext& c, std::vector<std::array<int, 3>> events);
    // Pattern `index` of the object's table (index == the count appends); `anims` index the clip list.
    std::string setPattern(EditorContext& c, uint32_t index, const anim::AnimPattern& pattern);

    // ---- import / export ----
    // A file read for the import dialog (glTF animations on a skin, BVH): the source, the proposed map and options.
    struct Import {
        edit::AnimSource source;
        edit::BoneMap map;
        edit::ImportOptions options;
        size_t clip = 0;       // which animation of the file
        std::string name;      // the new clip's name
        bool replace = false;  // replace the selected clip instead of adding a new one
        std::vector<std::string> report, warnings;
        size_t mapped = 0;
    };
    std::optional<Import> import_;
    std::string openImport(EditorContext& c, const std::string& file);           // fills import_ (mapped automatically)
    void remap(EditorContext& c);                                                // the map changed: the report again
    std::string applyImport(EditorContext& c);                                   // retargets and stores it (one undo step)
    std::string exportClip(EditorContext& c, const std::string& dir, const std::string& name); // glTF of the subject with the clip
    std::vector<std::string> exportedFiles;                                      // the last export's files

    // Pose handles: the axes of the bone `segment` at the current time, for drawing and hit tests (EditorContext's preview).
    struct Axes { glm::vec3 origin{0}, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}; };
    Axes axesOf(EditorContext& c, size_t segment) const;

private:
    // Stores `edit` (the whole object's document) as one transaction; syncs the workbench.
    std::string store(EditorContext& c, const anim::ObjectAnimEdits& e, const std::string& label, uint64_t mergeKey);
    // Runs fn on the selected clip's ClipEdit (made from the shown clip when the clip is retail and unedited).
    std::string mutate(EditorContext& c, const std::string& label, uint64_t mergeKey,
                       const std::function<std::string(anim::ClipEdit&, const scene::Skeleton*)>& fn);
    std::string objectKey(const EditorContext& c) const;
    anim::ObjectAnimEdits current(EditorContext& c) const;
    edit::animedit::KeyBlock keys_;
    struct ClipCopy { anim::Clip clip; std::string name; std::optional<std::vector<anim::ClipCommand>> commands; };
    std::optional<ClipCopy> clip_;
    uint64_t dragMerge_ = 0, dragCount_ = 0;
    // drag start: the bone's world rotation / parent world rotation / translation
    glm::quat dragWorld_{1, 0, 0, 0}, dragParent_{1, 0, 0, 0};
    glm::vec3 dragRot_{0}, dragTrans_{0};
    uint32_t dragKey_ = 0;
    int dragSegment_ = -1;
};

// The editing commands: "anim.edit-mode", "anim.insert-keys" ... (AnimEditing.cpp).
void registerAnimEditCommands(CommandRegistry& r);

// The clip's command events {command, parameter, frame} <-> the engine's records.
std::vector<std::array<int, 3>> eventsOf(const std::vector<anim::ClipCommand>& cmds);
std::vector<anim::ClipCommand> commandsOf(const std::vector<std::array<int, 3>>& events);

} // namespace ou::editor
