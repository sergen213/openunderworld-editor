// The Validation panel's run: edit::validate over the open project and the World's loaded units (docs/debugging.md).
#pragma once

#include <vector>

#include "edit/Validation.hpp"

namespace ou::editor {

struct EditorContext;

// Fills ctx.validation (and ctx.validatedFrame) and returns it.
const std::vector<edit::Issue>& validateLevel(EditorContext& ctx);

} // namespace ou::editor
