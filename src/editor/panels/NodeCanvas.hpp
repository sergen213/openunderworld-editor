// A pannable, zoomable node-graph canvas drawn with Dear ImGui draw lists (the Event Graph panel's authored graphs and
// level wiring). Own code rather than a node-editor library: the two views need boxes, pins, bezier links and hit
// tests only, and the pinned Dear ImGui (1.93 docking) is newer than the node libraries were written against.
#pragma once

#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <imgui.h>

namespace ou::editor {

class NodeCanvas {
public:
    glm::vec2 pan{40, 40}; // canvas origin's offset in the view (screen pixels / zoom)
    float zoom = 1;

    // Opens the canvas child window filling the remaining space, draws the grid, takes middle-drag / right-drag pan and
    // wheel zoom. Always pair with end().
    void begin(const char* id);
    void end();
    bool hovered() const { return hovered_; }      // the mouse is over the canvas (not over another window)
    bool rightClicked() const { return rightClick_; } // a right click without a pan drag: the context menu
    ImDrawList* drawList() const { return dl_; }

    ImVec2 toScreen(glm::vec2 p) const { return {origin_.x + (p.x + pan.x) * zoom, origin_.y + (p.y + pan.y) * zoom}; }
    glm::vec2 toCanvas(ImVec2 s) const { return {(s.x - origin_.x) / zoom - pan.x, (s.y - origin_.y) / zoom - pan.y}; }
    glm::vec2 mouse() const { return toCanvas(ImGui::GetIO().MousePos); }

    struct NodeView {
        std::string title;
        ImU32 color = IM_COL32(80, 80, 90, 255); // header
        std::vector<std::string> inputs, outputs; // pin labels, top to bottom
        std::vector<std::string> lines;           // body text under the pins
        bool selected = false;
        bool highlight = false; // drawn with a bright frame (fired just now, a neighbour)
        std::string badge;      // right of the title (a fire count)
    };
    struct NodeHit {
        ImVec2 min, max;
        std::vector<ImVec2> in, out; // pin centres (screen)
        bool hovered = false;        // the node, not one of its pins
        int inHovered = -1, outHovered = -1;
    };
    // Draws a node with its top-left at canvas `pos`.
    NodeHit node(glm::vec2 pos, const NodeView& v);
    // A bezier link between two pin centres (screen); `hovered` when the mouse is within a few pixels of it.
    bool link(ImVec2 a, ImVec2 b, ImU32 color, float thickness = 2, bool dashed = false);
    // Pan / zoom so the canvas rectangle [lo, hi] fills the view.
    void frame(glm::vec2 lo, glm::vec2 hi);
    ImVec2 viewSize() const { return size_; }

private:
    ImDrawList* dl_ = nullptr;
    ImVec2 origin_{0, 0}, size_{0, 0};
    bool hovered_ = false, rightClick_ = false, panning_ = false;
    ImVec2 rightDown_{0, 0};
};

} // namespace ou::editor
