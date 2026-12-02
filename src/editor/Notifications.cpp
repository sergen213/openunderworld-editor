#include "editor/Notifications.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>

#include <imgui.h>

namespace ou::editor {

double Notifications::now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void Notifications::push(Level level, std::string text, double seconds) {
    static constexpr const char* kPrefix[] = {"", "warning: ", "error: "};
    std::fprintf(stderr, "ou-editor: %s%s\n", kPrefix[size_t(level)], text.c_str());
    toasts_.push_back({level, std::move(text), now() + seconds});
    while (toasts_.size() > kMax) toasts_.pop_front();
}

void Notifications::status(std::string text, double seconds) {
    status_ = std::move(text), statusUntil_ = now() + seconds;
}

const std::deque<Notifications::Toast>& Notifications::toasts(double t) {
    std::erase_if(toasts_, [&](const Toast& x) { return x.until <= t; });
    return toasts_;
}

const std::string& Notifications::status(double t) {
    if (t >= statusUntil_) status_.clear();
    return status_;
}

void Notifications::draw(float x, float y, float width, float height) {
    // the foreground draw list: above every window (a click into the viewport brings its dock host to the front)
    const double t = now();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float wrap = std::max(200.0f, width * 0.5f), pad = 8;
    float bottom = y + height - 10;
    for (auto it = toasts(t).rbegin(); it != toasts_.rend() && bottom > y; ++it) { // newest at the bottom
        const float alpha = float(std::min(1.0, (it->until - t) / 0.5)); // fades in its last half second
        const ImVec2 size = ImGui::CalcTextSize(it->text.c_str(), nullptr, false, wrap);
        const ImVec2 lo{x + width - 10 - size.x - 2 * pad, bottom - size.y - 2 * pad}, hi{x + width - 10, bottom};
        const ImU32 text = it->level == Level::Error ? IM_COL32(255, 107, 102, 255) : it->level == Level::Warning ? IM_COL32(255, 204, 89, 255)
                                                                                                             : IM_COL32(230, 230, 230, 255);
        dl->AddRectFilled(lo, hi, ImGui::GetColorU32(IM_COL32(28, 28, 31, 235), alpha), 3);
        dl->AddRect(lo, hi, ImGui::GetColorU32(text, 0.6f * alpha), 3);
        dl->AddText(nullptr, 0, {lo.x + pad, lo.y + pad}, ImGui::GetColorU32(text, alpha), it->text.c_str(), nullptr, wrap);
        bottom = lo.y - 6;
    }
}

} // namespace ou::editor
