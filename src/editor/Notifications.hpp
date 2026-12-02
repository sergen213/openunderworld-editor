// Messages for the user (docs/ARCHITECTURE.md §5): toasts in the viewport's corner that fade after a few seconds, and
// the status bar's message. Every toast also goes to stderr ("ou-editor: warning: ..."), so the Log panel keeps it.
#pragma once

#include <cstdint>
#include <deque>
#include <string>

namespace ou::editor {

class Notifications {
public:
    enum class Level : uint8_t { Info, Warning, Error };
    struct Toast {
        Level level;
        std::string text;
        double until; // seconds (now() clock)
    };
    static constexpr size_t kMax = 6;      // older toasts drop off
    static constexpr double kSeconds = 5;  // a toast's life

    void info(std::string text) { push(Level::Info, std::move(text)); }
    void warn(std::string text) { push(Level::Warning, std::move(text)); }
    void error(std::string text) { push(Level::Error, std::move(text)); }
    void push(Level level, std::string text, double seconds = kSeconds);
    void status(std::string text, double seconds = kSeconds); // the status bar's message

    // The live ones at `now` (expired toasts and status dropped).
    const std::deque<Toast>& toasts(double now);
    const std::string& status(double now);
    // Draws the toasts in the rectangle's bottom-right corner (ImGui; call inside a frame).
    void draw(float x, float y, float width, float height);

    static double now(); // monotonic seconds

private:
    std::deque<Toast> toasts_;
    std::string status_;
    double statusUntil_ = 0;
};

} // namespace ou::editor
