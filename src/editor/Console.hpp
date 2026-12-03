// The Console panel's interpreter (docs/debugging.md): one line runs an editor command by id or a built-in (help,
// commands, run, get, set, tp, cam, stats, clear). Output and history live here so scenarios can drive it.
#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace ou::editor {

struct EditorContext;

class Console {
public:
    struct Line {
        enum class Kind : uint8_t { Input, Output, Error };
        Kind kind = Kind::Output;
        std::string text;
    };
    static constexpr size_t kMaxLines = 2000, kMaxHistory = 100;

    // Runs `line` (echoed); true when it succeeded. Its output is appended to lines().
    bool execute(EditorContext& ctx, const std::string& line);
    // Completions of `line`'s last word: built-ins and command ids for the first word, command ids after "run" /
    // "commands", preference keys after "get" / "set". Sorted.
    std::vector<std::string> complete(const EditorContext& ctx, const std::string& line) const;

    const std::deque<Line>& lines() const { return lines_; }
    const std::vector<std::string>& history() const { return history_; }
    void clear() { lines_.clear(); }
    void print(std::string text) { out(std::move(text)); } // an output line (completion lists)

private:
    void out(std::string text, Line::Kind k = Line::Kind::Output);
    std::deque<Line> lines_;
    std::vector<std::string> history_;
};

} // namespace ou::editor
