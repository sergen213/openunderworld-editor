// Search Everywhere (docs/workflow.md): one popup (Ctrl+T, or Shift twice) finding commands, panels, levels, the
// loaded units' instances, content assets and preferences; Enter acts on the highlighted result: runs the command,
// opens the panel, opens the level, selects and focuses the instance, selects the asset in the Content Browser, shows
// the preference's value in the Console. With no text it lists the recent levels and assets.
#pragma once

#include <string>
#include <vector>

namespace ou::editor {

struct EditorContext;
class CommandRegistry;

struct SearchResult {
    enum class Kind : unsigned char { Command, Panel, Level, Instance, Asset, Preference };
    Kind kind;
    std::string label;  // shown
    std::string detail; // shown dimmed (shortcut, key, folder, value)
    std::string target; // command id, panel id, unit, instance key "unit/kind:id", asset id, preference pointer
};
const char* kindName(SearchResult::Kind k); // "Command", ...

// Every word of `query` (case-insensitive) in "kind label detail target"; at most `perKind` of each kind.
std::vector<SearchResult> searchEverywhere(EditorContext& ctx, const std::string& query, size_t perKind = 25);
// What Enter does with it: "" = done, else why not.
std::string activate(EditorContext& ctx, const SearchResult& r);

void openSearch();
bool searchOpen();
// Every frame (Workspace): Shift pressed twice, the popup.
void drawSearch(EditorContext& ctx);
void registerSearchCommands(CommandRegistry& r); // "tools.search" (Ctrl+T)

} // namespace ou::editor
