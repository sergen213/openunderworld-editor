// The process's stderr (the engine's log: plain fprintf(stderr, "ou-game: ...")) captured for the Log panel: fd 2 goes
// to a pipe read by a thread that still echoes every byte to the real stderr and splits it into lines.
#pragma once

#include <array>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ou::editor {

enum class Severity : uint8_t { Info, Warning, Error };
Severity severityOf(const std::string& line); // by the engine's wording ("error", "failed", "warning", ...)

struct LogLine {
    std::string text;
    Severity severity = Severity::Info;
};

class LogCapture {
public:
    LogCapture() = default;
    ~LogCapture() { stop(); }
    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    bool start(); // false: stderr stays as it was (no pipe)
    void stop();  // stderr back to the original, the reader joined
    // Lines number `from` on (counted since start; the oldest beyond kKeep are gone) appended to `out`; returns the
    // count of lines so far.
    size_t fetch(size_t from, std::vector<LogLine>& out) const;
    void add(std::string text); // a line of the reader (also: tests)
    // Lines per Severity since start or the last resetCounts (the status bar's error / warning counters).
    std::array<size_t, 3> counts() const;
    void resetCounts();

    static constexpr size_t kKeep = 20000;

private:
    void read();
    int pipeRead_ = -1, savedStderr_ = -1;
    std::thread reader_;
    mutable std::mutex mutex_;
    std::deque<LogLine> lines_;
    size_t total_ = 0;
    std::array<size_t, 3> counts_{};
};

} // namespace ou::editor
