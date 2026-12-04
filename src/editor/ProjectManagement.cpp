// Project management (EditorContext.hpp "project management"; docs/projects.md): Save As, the recent list's pruning,
// reverting a level, deleting unused imported meshes, project settings.
#include <filesystem>

#include "edit/Import.hpp"
#include "editor/EditorContext.hpp"
#include "editor/ImportExport.hpp"

namespace ou::editor {

namespace fs = std::filesystem;

std::string EditorContext::saveProjectAs(const fs::path& dir) {
    if (!project) return "no project open";
    if (mode != Mode::Edit) return "stop Play / Simulate first";
    if (edits) edits->flush();
    const fs::path from = project->dir();
    try {
        project->saveAs(dir, gameDir.empty() ? project->gameDir() : gameDir, originals);
    } catch (const std::exception& e) {
        return e.what();
    }
    history.markSaved();
    recovered = settingsDirty = false;
    addRecent(project->dir());
    notify.status("Saved " + project->name() + " as " + project->dir().string());
    std::fprintf(stderr, "ou-editor: project %s saved as %s (from %s)\n", project->name().c_str(), project->dir().c_str(), from.c_str());
    return "";
}

std::vector<std::string> EditorContext::pruneRecentProjects() {
    std::vector<std::string> gone;
    for (const auto& dir : recentProjects()) {
        std::error_code ec;
        if (fs::exists(fs::path(dir) / "project.json", ec)) continue;
        prefs.forgetProject(dir);
        notify.warn("Recent Projects: " + dir + " is gone (no project.json); removed from the list");
        gone.push_back(dir);
    }
    if (!gone.empty()) prefs.save();
    return gone;
}

edit::Result EditorContext::revertLevel(const std::string& unit) {
    if (const auto why = editBlocked(); !why.empty()) return {false, why, {}, {}};
    if (!project->find(unit) || project->find(unit)->empty()) return {false, unit + " has no overrides", {}, {}};
    return edits->replaceDocument(unit, edit::Document(unit), "Revert " + unit);
}

void EditorContext::confirmRevertLevel(const std::string& unit) {
    const edit::Document* d = project ? project->find(unit) : nullptr;
    prompt = Prompt{"Revert Level",
                    "Remove all " + std::to_string(d ? d->records() : 0) + " override records of " + unit +
                        " (placements, lights, environment, metadata)? The level returns to the game data's own. Undo brings "
                        "them back; its event graph stays.",
                    "", false, {"Revert", "Cancel"}, [unit](EditorContext& c, size_t b, const std::string&) {
                        if (b == 0) c.report(c.revertLevel(unit));
                    }};
}

void EditorContext::confirmDeleteUnusedMeshes() {
    edit::AssetRegistry* r = registry(*this);
    if (!r) return notify.error("open a project first");
    const auto unused = edit::unusedModels(*r, *project);
    if (unused.empty()) return notify.info("every imported mesh is placed somewhere");
    std::string list;
    for (const auto& k : unused) list += "\n  " + k;
    prompt = Prompt{"Delete Unused Meshes",
                    "Delete " + std::to_string(unused.size()) + " imported mesh(es) no level places, with their imported source copies?" +
                        list + "\nThis cannot be undone.",
                    "", false, {"Delete", "Cancel"}, [unused](EditorContext& c, size_t b, const std::string&) {
                        if (b != 0) return;
                        edit::AssetRegistry* r = registry(c);
                        if (!r) return;
                        try {
                            for (const auto& k : unused) edit::removeEntry(*r, k);
                        } catch (const std::exception& e) {
                            return c.notify.error(std::string("delete unused meshes: ") + e.what());
                        }
                        relistContent(c);
                        c.notify.info("deleted " + std::to_string(unused.size()) + " unused imported mesh(es)");
                    }};
}

void EditorContext::editProjectSettings(const std::function<void(edit::Project&)>& change) {
    if (!project) return;
    change(*project);
    settingsDirty = true;
}

} // namespace ou::editor
