#include "editor/panels/NodeCanvas.hpp"

#include <algorithm>
#include <cmath>

namespace ou::editor {
namespace {

ImVec2 add(ImVec2 a, ImVec2 b) { return {a.x + b.x, a.y + b.y}; }
float dist2(ImVec2 a, ImVec2 b) { return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y); }

// distance squared from p to the segment ab
float segDist2(ImVec2 p, ImVec2 a, ImVec2 b) {
    const ImVec2 ab{b.x - a.x, b.y - a.y};
    const float len = ab.x * ab.x + ab.y * ab.y;
    const float t = len > 0 ? std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / len, 0.0f, 1.0f) : 0;
    return dist2(p, {a.x + ab.x * t, a.y + ab.y * t});
}

} // namespace

void NodeCanvas::begin(const char* id) {
    ImGui::BeginChild(id, {0, 0}, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove);
    origin_ = ImGui::GetCursorScreenPos();
    size_ = ImGui::GetContentRegionAvail();
    size_.x = std::max(size_.x, 50.0f), size_.y = std::max(size_.y, 50.0f);
    dl_ = ImGui::GetWindowDrawList();
    // the canvas takes the mouse buttons (no window drag); nodes hit-test the mouse themselves
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##canvas", size_, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    hovered_ = ImGui::IsItemHovered();
    ImGuiIO& io = ImGui::GetIO();
    dl_->AddRectFilled(origin_, add(origin_, size_), IM_COL32(28, 28, 32, 255));
    const float step = 64 * zoom;
    if (step > 8) {
        for (float x = std::fmod(pan.x * zoom, step); x < size_.x; x += step)
            dl_->AddLine({origin_.x + x, origin_.y}, {origin_.x + x, origin_.y + size_.y}, IM_COL32(50, 50, 56, 255));
        for (float y = std::fmod(pan.y * zoom, step); y < size_.y; y += step)
            dl_->AddLine({origin_.x, origin_.y + y}, {origin_.x + size_.x, origin_.y + y}, IM_COL32(50, 50, 56, 255));
    }
    rightClick_ = false;
    if (hovered_ && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) rightDown_ = io.MousePos, panning_ = false;
    const bool rightDrag = ImGui::IsMouseDown(ImGuiMouseButton_Right) && ImGui::IsItemActive() && dist2(io.MousePos, rightDown_) > 16;
    if (rightDrag) panning_ = true;
    if ((ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0)) || rightDrag)
        pan.x += io.MouseDelta.x / zoom, pan.y += io.MouseDelta.y / zoom;
    if (hovered_ && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !panning_) rightClick_ = true;
    if (hovered_ && io.MouseWheel != 0) { // zoom about the mouse
        const glm::vec2 before = mouse();
        zoom = std::clamp(zoom * std::pow(1.15f, io.MouseWheel), 0.2f, 3.0f);
        const glm::vec2 after = mouse();
        pan += after - before;
    }
    dl_->PushClipRect(origin_, add(origin_, size_), true);
}

void NodeCanvas::end() {
    dl_->PopClipRect();
    ImGui::EndChild();
}

NodeCanvas::NodeHit NodeCanvas::node(glm::vec2 pos, const NodeView& v) {
    NodeHit h;
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize() * zoom, line = fs + 4 * zoom, pad = 6 * zoom, pinR = 4.5f * zoom;
    const auto width = [&](const std::string& s) { return font->CalcTextSizeA(fs, 1e9f, 0, s.c_str()).x; };
    float w = width(v.title) + (v.badge.empty() ? 0 : width(v.badge) + pad * 2);
    const size_t rows = std::max(v.inputs.size(), v.outputs.size());
    for (size_t r = 0; r < rows; ++r)
        w = std::max(w, (r < v.inputs.size() ? width(v.inputs[r]) : 0) + (r < v.outputs.size() ? width(v.outputs[r]) : 0) + pad * 4);
    for (const auto& l : v.lines) w = std::max(w, width(l));
    w += pad * 2;
    const float hgt = line + pad + float(rows) * line + float(v.lines.size()) * line + pad;
    h.min = toScreen(pos), h.max = {h.min.x + w, h.min.y + hgt};
    const ImVec2 m = ImGui::GetIO().MousePos;
    const float rounding = 4 * zoom;
    dl_->AddRectFilled(h.min, h.max, IM_COL32(44, 44, 50, 240), rounding);
    dl_->AddRectFilled(h.min, {h.max.x, h.min.y + line + pad / 2}, v.color, rounding, ImDrawFlags_RoundTop);
    dl_->AddText(font, fs, {h.min.x + pad, h.min.y + pad / 2}, IM_COL32(240, 240, 240, 255), v.title.c_str());
    if (!v.badge.empty())
        dl_->AddText(font, fs, {h.max.x - pad - width(v.badge), h.min.y + pad / 2}, IM_COL32(255, 230, 120, 255), v.badge.c_str());
    float y = h.min.y + line + pad;
    for (size_t r = 0; r < rows; ++r, y += line) {
        const float cy = y + line / 2;
        if (r < v.inputs.size()) {
            const ImVec2 c{h.min.x, cy};
            h.in.push_back(c);
            const bool over = dist2(m, c) < (pinR * 2.5f) * (pinR * 2.5f);
            if (over) h.inHovered = int(r);
            dl_->AddCircleFilled(c, pinR * (over ? 1.4f : 1), IM_COL32(160, 200, 255, 255));
            dl_->AddText(font, fs, {h.min.x + pad * 1.5f, y + 2 * zoom}, IM_COL32(210, 210, 210, 255), v.inputs[r].c_str());
        }
        if (r < v.outputs.size()) {
            const ImVec2 c{h.max.x, cy};
            h.out.push_back(c);
            const bool over = dist2(m, c) < (pinR * 2.5f) * (pinR * 2.5f);
            if (over) h.outHovered = int(r);
            dl_->AddCircleFilled(c, pinR * (over ? 1.4f : 1), IM_COL32(255, 200, 120, 255));
            dl_->AddText(font, fs, {h.max.x - pad * 1.5f - width(v.outputs[r]), y + 2 * zoom}, IM_COL32(210, 210, 210, 255), v.outputs[r].c_str());
        }
    }
    for (const auto& l : v.lines) {
        dl_->AddText(font, fs, {h.min.x + pad, y + 2 * zoom}, IM_COL32(170, 170, 170, 255), l.c_str());
        y += line;
    }
    if (v.selected || v.highlight)
        dl_->AddRect(h.min, h.max, v.selected ? IM_COL32(255, 160, 40, 255) : IM_COL32(120, 255, 140, 255), rounding, 2.5f * zoom);
    else
        dl_->AddRect(h.min, h.max, IM_COL32(90, 90, 100, 255), rounding);
    h.hovered = hovered_ && h.inHovered < 0 && h.outHovered < 0 && m.x >= h.min.x && m.x <= h.max.x && m.y >= h.min.y && m.y <= h.max.y;
    return h;
}

bool NodeCanvas::link(ImVec2 a, ImVec2 b, ImU32 color, float thickness, bool dashed) {
    const float dx = std::max(std::abs(b.x - a.x) * 0.5f, 40 * zoom);
    const ImVec2 c1{a.x + dx, a.y}, c2{b.x - dx, b.y};
    constexpr int kSegs = 24;
    ImVec2 pts[kSegs + 1];
    for (int i = 0; i <= kSegs; ++i) { // the cubic bezier, sampled (hit test and dashes)
        const float t = float(i) / kSegs, u = 1 - t;
        pts[i] = {u * u * u * a.x + 3 * u * u * t * c1.x + 3 * u * t * t * c2.x + t * t * t * b.x,
                  u * u * u * a.y + 3 * u * u * t * c1.y + 3 * u * t * t * c2.y + t * t * t * b.y};
    }
    const ImVec2 m = ImGui::GetIO().MousePos;
    bool over = false;
    for (int i = 0; i < kSegs && !over; ++i) over = segDist2(m, pts[i], pts[i + 1]) < 25;
    over = over && hovered_;
    const float th = thickness * zoom * (over ? 1.8f : 1);
    if (dashed) {
        for (int i = 0; i < kSegs; i += 2) dl_->AddLine(pts[i], pts[i + 1], color, th);
    } else {
        dl_->AddPolyline(pts, kSegs + 1, color, th);
    }
    return over;
}

void NodeCanvas::frame(glm::vec2 lo, glm::vec2 hi) {
    const glm::vec2 span = glm::max(hi - lo, glm::vec2(1)) + glm::vec2(80);
    zoom = std::clamp(std::min(size_.x / span.x, size_.y / span.y), 0.2f, 1.5f);
    pan = -lo + glm::vec2(40) / zoom;
}

} // namespace ou::editor
