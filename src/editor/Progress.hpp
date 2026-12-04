// Long operations in progress (docs/workflow.md), read from the services that run them: the placement palette's unit
// scan, the asset catalog's header scan, thumbnails being made, a level loading, a level preview capture. The status
// bar shows them (a bar each); the loading screen shows the level load.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace ou::editor {

struct EditorContext;

struct ProgressTask {
    std::string label; // "Scanning placement palette"
    size_t done = 0, total = 0; // total 0: no count known (indeterminate)
};

// What runs now; never makes a service that does not exist yet.
std::vector<ProgressTask> progressTasks(EditorContext& ctx);
// The status bar's part (inside its menu bar): one small bar per task. Also records them for progressSeen().
void drawProgress(EditorContext& ctx);
// Labels drawProgress has shown since start (tests: an operation that was short still showed).
const std::vector<std::string>& progressSeen();

} // namespace ou::editor
