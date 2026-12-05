// The Animation panel's editing commands (docs/animation.md "Editing"): every one runs an AnimEditor operation on the
// selected clip (one undo step each), for the menu, the palette and the editor tests. Operations that need typed values
// (a name, a file, a key count) have their fields in the panel; their commands here open the panel on that tab.
#include "editor/AnimEditor.hpp"

#include <imgui.h>

#include "editor/CommandRegistry.hpp"
#include "editor/EditorContext.hpp"

namespace ou::editor {

namespace {

std::string whyEdit(EditorContext& c) { return c.animEdit.why(c); }

void report(EditorContext& c, const std::string& err) {
    if (!err.empty()) c.notify.error(err);
}

void add(CommandRegistry& r, std::string id, std::string label, std::string tip, std::function<std::string(EditorContext&)> op) {
    r.add({std::move(id), std::move(label), "Animation", ImGuiKey_None, std::move(tip), whyEdit, [op = std::move(op)](EditorContext& c) { report(c, op(c)); }});
}

void openTab(EditorContext& c, const char* tab) {
    c.animEdit.editMode = true;
    c.anim.tab = tab;
    if (Panel* p = c.panel("Animation")) p->visible = true, ImGui::SetWindowFocus(p->id().c_str());
}

} // namespace

void registerAnimEditCommands(CommandRegistry& r) {
    r.add({"anim.edit-mode", "Animation Edit Mode", "Animation", ImGuiKey_None,
           "Switches the Animation panel's Edit mode (dope sheet, curves, pose handles, clip tools, import / export).", {},
           [](EditorContext& c) { c.animEdit.editMode = !c.animEdit.editMode; }, [](EditorContext& c) { return c.animEdit.editMode; }});
    add(r, "anim.insert-keys", "Insert Key After Current", "Adds a key after the current one (interpolated).", [](EditorContext& c) { return c.animEdit.insertKeys(c, 1); });
    add(r, "anim.delete-keys", "Delete Selected Keys", "Removes the selected keys (the current key when none are selected).", [](EditorContext& c) { return c.animEdit.deleteKeys(c); });
    add(r, "anim.duplicate-keys", "Duplicate Selected Keys", "Repeats the selected keys after themselves.", [](EditorContext& c) { return c.animEdit.duplicateKeys(c); });
    add(r, "anim.move-keys-earlier", "Move Selected Keys Earlier", "Moves the selected keys one key earlier in time.", [](EditorContext& c) { return c.animEdit.moveKeys(c, -1); });
    add(r, "anim.move-keys-later", "Move Selected Keys Later", "Moves the selected keys one key later in time.", [](EditorContext& c) { return c.animEdit.moveKeys(c, 1); });
    add(r, "anim.trim", "Trim Clip To Selection", "Keeps only the selected keys.", [](EditorContext& c) { return c.animEdit.trim(c); });
    add(r, "anim.reverse", "Reverse Clip", "Plays the clip backwards.", [](EditorContext& c) { return c.animEdit.reverse(c); });
    add(r, "anim.loop-blend", "Loop-Blend Clip", "Blends the last 4 keys into the first so the clip loops.", [](EditorContext& c) { return c.animEdit.loopBlend(c, 4); });
    add(r, "anim.mirror", "Mirror Clip Left / Right", "Swaps the left and right sides of the pose in every key (twice = the clip again).", [](EditorContext& c) { return c.animEdit.mirror(c); });
    add(r, "anim.speed-double", "Clip Twice As Fast", "Halves the time per key.", [](EditorContext& c) {
        const auto* ci = c.anim.clip();
        return c.animEdit.setSpeed(c, uint16_t(std::max<int>(1, ci->clip->timePerKey / 2)));
    });
    add(r, "anim.speed-half", "Clip Half As Fast", "Doubles the time per key.", [](EditorContext& c) {
        const auto* ci = c.anim.clip();
        return c.animEdit.setSpeed(c, uint16_t(std::min<int>(65535, ci->clip->timePerKey * 2)));
    });
    add(r, "anim.root-scale-double", "Root Motion x2", "Doubles how far the clip's root moves.", [](EditorContext& c) { return c.animEdit.rootMotionScale(c, 2.0f); });
    add(r, "anim.root-scale-half", "Root Motion x0.5", "Halves how far the clip's root moves.", [](EditorContext& c) { return c.animEdit.rootMotionScale(c, 0.5f); });
    add(r, "anim.root-zero", "Zero Horizontal Root Motion", "Keeps the clip's root in place horizontally.", [](EditorContext& c) { return c.animEdit.rootMotionZero(c, 3); });
    add(r, "anim.copy-keys", "Copy Selected Keys", "Copies the selected keys (every bone and channel).", [](EditorContext& c) { return c.animEdit.copyKeys(c); });
    r.add({"anim.paste-keys", "Paste Keys At Current", "Animation", ImGuiKey_None, "Overwrites the keys from the current one with the copied keys.",
           [](EditorContext& c) { auto w = whyEdit(c); return w.empty() && !c.animEdit.hasKeyClipboard() ? "Copy keys first." : w; },
           [](EditorContext& c) { report(c, c.animEdit.pasteKeys(c, false)); }});
    add(r, "anim.copy-clip", "Copy Clip", "Copies the selected clip.", [](EditorContext& c) { return c.animEdit.copyClip(c); });
    r.add({"anim.paste-clip", "Paste Clip As New", "Animation", ImGuiKey_None, "Adds the copied clip as a new clip of this subject (named after the original).",
           [](EditorContext& c) { auto w = whyEdit(c); return w.empty() && !c.animEdit.hasClipClipboard() ? "Copy a clip first." : w; },
           [](EditorContext& c) { report(c, c.animEdit.pasteClip(c, "")); }});
    add(r, "anim.duplicate-clip", "Duplicate Clip", "Adds a copy of the selected clip as a new clip.", [](EditorContext& c) { return c.animEdit.duplicateClip(c, ""); });
    r.add({"anim.revert-clip", "Revert Clip To The Game's", "Animation", ImGuiKey_None, "Drops this project's edits of the selected clip.",
           [](EditorContext& c) { auto w = whyEdit(c); return w.empty() && !c.anim.isEdited(*c.anim.clip()) ? "This clip has no edits." : w; },
           [](EditorContext& c) { report(c, c.animEdit.revertClip(c)); }});
    r.add({"anim.revert-object", "Revert All Animation Edits Of This Subject", "Animation", ImGuiKey_None, "Drops every animation edit of the subject's object.",
           [](EditorContext& c) { auto w = whyEdit(c); return w.empty() && c.anim.edits().empty() ? "This subject has no animation edits." : w; },
           [](EditorContext& c) { report(c, c.animEdit.revertObject(c)); }});
    r.add({"anim.import", "Import Animation...", "Animation", ImGuiKey_None, "Opens the Animation panel's import tab (glTF with a skin, BVH): bone map, report, new clip or replace.", {},
           [](EditorContext& c) { openTab(c, "Import / Export"); }});
    r.add({"anim.export", "Export Clip...", "Animation", ImGuiKey_None, "Opens the Animation panel's export section (the model with the clip as a glTF animation).", {},
           [](EditorContext& c) { openTab(c, "Import / Export"); }});
}

} // namespace ou::editor
