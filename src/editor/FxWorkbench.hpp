// The Effects panel's model (docs/effects.md): an object's decoded effects (fx::Library: particle emitters, glows,
// ribbons, bolts, lights, fades, event records) and their preview in the viewport at the selection: the birth records or
// one particle definition started on fx::System as an editor owner (kOwner), advanced by the editor at 60 Hz in Edit
// mode. Tweaks change an editor-local copy of the decoded definitions that only the preview starts (the game data and
// what the world runs stay as decoded); they are not saved.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include <glm/glm.hpp>
#include <nlohmann/json_fwd.hpp>

#include "fx/Fx.hpp"

namespace ou::editor {

struct EditorContext;

class FxWorkbench {
public:
    static constexpr int32_t kOwner = 0x7E0FFEC7; // outside intro uids and the editor's added range
    std::string object;
    std::shared_ptr<const fx::ObjectFx> original;
    std::shared_ptr<fx::ObjectFx> edited; // the tweaked copy (starts equal to original)
    bool tweaked = false;
    std::optional<glm::mat4> at;          // the preview's object matrix (the selection's world matrix)

    std::string select(EditorContext& ctx, const std::string& objectName, std::optional<glm::mat4> where = {});
    std::string fromSelection(EditorContext& ctx); // the selected instance's object at its world matrix
    void resetTweaks();
    int birthRecords() const; // enabled event-0 effect records (what startBirth runs)

    // def < 0: the birth records; else particle definition `def`. Edit mode only (in Play the world runs effects).
    std::string preview(EditorContext& ctx, int def = -1);
    void stopPreview(EditorContext& ctx);
    bool previewing = false;
    int started = 0; // what the last preview started (startBirth's count, or 1)
    bool live(const EditorContext& ctx) const; // the preview owner still has emitters / particles / glows

    bool focus = false; // a request: the panel comes to the front once (editor tests)
    void update(EditorContext& ctx, double dt); // advances the effects while a preview (or its tail) runs in Edit mode

private:
    double acc_ = 0, tail_ = 0;
};

std::optional<std::string> fxStep(EditorContext& c, const std::string& d, const nlohmann::json& s);
std::optional<nlohmann::json> fxProbe(EditorContext& c, const std::string& name);

} // namespace ou::editor
