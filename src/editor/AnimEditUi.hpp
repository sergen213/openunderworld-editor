// The Animation panel's Edit mode widgets (docs/animation.md "Editing"): toolbar, dope sheet, curve editor, pose fields,
// clip tools, events and patterns, import / export with the bone map, and the preview's bone handles (pick a bone,
// rotate / move it at the current key). Everything it changes goes through AnimEditor (undoable project edits); it only
// owns what a frame of UI needs (zoom, scroll, drag in progress, text fields).
#pragma once

#include <array>
#include <set>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <imgui.h>

#include "editor/EditorContext.hpp"

namespace ou::editor {

class AnimEditUi {
public:
    std::string error; // the last refused operation, shown under the toolbar

    void toolbar(EditorContext& ctx);                                  // Edit mode switch, undo / redo, save, revert, dirty marker
    void dopeSheet(EditorContext& ctx);
    void curves(EditorContext& ctx);
    void pose(EditorContext& ctx);
    void tools(EditorContext& ctx);
    void eventsAndPatterns(EditorContext& ctx);
    void importExport(EditorContext& ctx);
    // Over the preview image (top-left `p0`, `side` px): ghost bones, bone picking and the rotate / move handles. Returns
    // true while a handle or a picked bone uses the mouse (the panel then does not orbit).
    bool previewOverlay(EditorContext& ctx, ImVec2 p0, float side);

private:
    void exportSection(EditorContext& ctx);
    void run(const std::string& err) { error = err; }
    // dope sheet
    float dopeZoom_ = 10;
    std::set<int> expanded_;
    bool boxing_ = false, moving_ = false;
    ImVec2 boxStart_{0, 0};
    int moveDelta_ = 0;
    int moveAnchor_ = 0;
    // curves
    int curveGroup_ = 0; // 0 rotation (Euler degrees), 1 translation
    int curveDragKey_ = -1, curveDragAxis_ = -1;
    float curveZoomY_ = 1;
    // pose fields
    glm::vec3 poseEuler_{0}, poseTrans_{0};
    // handles
    int handleAxis_ = -1;       // the ring / arrow in use (0..2)
    float handleStartAngle_ = 0;
    ImVec2 handleStartMouse_{0, 0};
    // tools
    int insertCount_ = 1, newKeyCount_ = 10, blendKeys_ = 4, speedUnits_ = 100;
    float rootFactor_ = 1.0f;
    bool rootAxes_[3] = {true, true, false};
    std::string newName_ = "clip", renameTo_;
    // events / patterns
    int patternIndex_ = -1;
    std::string animsText_;
    int patternFor_ = -2;
    // import / export
    std::string importPath_, exportDir_ = "export", exportName_;
};

} // namespace ou::editor
