// Editor-test steps and probes for project management (EditorTest.hpp lists them): Save As, Project Settings, level
// revert, unused imported meshes, the recent-project list and the start screen. Steps act as the UI does, through
// EditorContext (the prompts they open are answered with the core "prompt" step).
#include <filesystem>
#include <fstream>
#include <sstream>

#include "edit/Import.hpp"
#include "editor/EditorContext.hpp"
#include "editor/ImportExport.hpp"
#include "editor/TestModule.hpp"

namespace ou::editor {
namespace {

namespace fs = std::filesystem;

std::vector<std::string> pruned; // what the last prune-recent removed

std::optional<std::string> projectStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    if (d == "add-recent") {
        c.prefs.touchProject(fs::absolute(s["path"].get<std::string>()).lexically_normal().string());
        c.prefs.save();
        return "";
    }
    if (d == "prune-recent") return pruned = c.pruneRecentProjects(), "";
    if (d != "save-project-as" && d != "project-settings" && d != "revert-level" && d != "delete-unused-meshes") return std::nullopt;
    if (!c.project) return std::string("no project open");
    if (d == "save-project-as") return c.saveProjectAs(fs::absolute(s["path"].get<std::string>()));
    if (d == "project-settings") {
        c.editProjectSettings([&](edit::Project& p) {
            if (s.contains("name")) p.setName(s["name"]);
            if (s.contains("description")) p.details().description = s["description"];
            if (s.contains("author")) p.details().author = s["author"];
            if (s.contains("notes")) p.details().notes = s["notes"];
            if (s.contains("startLevel")) p.settings()["startLevel"] = s["startLevel"];
            if (s.value("bindGameDir", false)) p.setGameDir(c.gameDir);
        });
        return "";
    }
    if (d == "revert-level") return c.confirmRevertLevel(s["unit"]), "";
    if (d == "delete-unused-meshes") return c.confirmDeleteUnusedMeshes(), "";
    return std::nullopt;
}

std::optional<nlohmann::json> projectProbe(EditorContext& c, const std::string& n) {
    const auto names = [](const std::vector<std::string>& dirs) {
        std::vector<std::string> out;
        for (const auto& d : dirs) out.push_back(fs::path(d).filename().string());
        return out;
    };
    if (n == "recent.projects") return c.recentProjects();
    if (n == "recent.names") return names(c.recentProjects());
    if (n == "recent.pruned") return names(pruned);
    if (n == "startScreen") return c.startScreen;
    if (!n.starts_with("project.") && !n.starts_with("level.")) return std::nullopt;
    if (!c.project) return nlohmann::json();
    const edit::Project& p = *c.project;
    if (n == "project.description") return p.details().description;
    if (n == "project.author") return p.details().author;
    if (n == "project.notes") return p.details().notes;
    if (n == "project.startLevel") return p.settings().value("startLevel", std::string());
    if (n == "project.dir") return p.dir().string();
    if (n == "project.version") return p.openedVersion();
    if (n == "project.gameDirMatches") return !c.gameDir.empty() && fs::path(p.gameDir()) == c.gameDir;
    if (n == "project.levels") {
        std::vector<std::string> l;
        for (const auto& [u, doc] : p.documents())
            if (!doc.empty()) l.push_back(u);
        return l;
    }
    if (n == "project.unusedMeshes") {
        edit::AssetRegistry* r = registry(c);
        return r ? nlohmann::json(edit::unusedModels(*r, p)) : nlohmann::json();
    }
    if (n.starts_with("level.")) { // level.<unit>.records|unsaved
        const auto dot = n.rfind('.');
        const std::string unit = n.substr(6, dot - 6), field = n.substr(dot + 1);
        const edit::Document* doc = p.find(unit);
        if (field == "records") return doc ? doc->records() : 0;
        if (field == "unsaved") {
            const fs::path file = p.dir() / "levels" / (unit + ".json");
            if (!fs::exists(file)) return doc && !doc->empty();
            std::ifstream in(file, std::ios::binary);
            std::ostringstream t;
            t << in.rdbuf();
            return !doc || t.str() != doc->toJson();
        }
    }
    return std::nullopt;
}

std::string projectCheck(const std::string& d, const nlohmann::json& s) {
    if ((d == "save-project-as" || d == "add-recent") && !s.value("path", std::string()).size()) return d + " needs \"path\"";
    if (d == "revert-level" && !s.value("unit", std::string()).size()) return "revert-level needs \"unit\"";
    return "";
}

const TestModuleRegistration kProjectTests{{.name = "project",
                                            .order = 210,
                                            .steps = {"save-project-as", "project-settings", "revert-level", "delete-unused-meshes",
                                                      "add-recent", "prune-recent"},
                                            .step = projectStep,
                                            .probe = projectProbe,
                                            .check = projectCheck}};

} // namespace
} // namespace ou::editor
