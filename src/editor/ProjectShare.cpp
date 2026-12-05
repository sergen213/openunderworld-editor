#include "editor/ProjectShare.hpp"

#include <cstdlib>

#include "config/Config.hpp"
#include "edit/Project.hpp"
#include "editor/CommandRegistry.hpp"
#include "editor/GameWindow.hpp"
#include "project/Package.hpp"

#ifndef OU_EDITOR_VERSION
#define OU_EDITOR_VERSION "dev"
#endif
#ifndef OU_ENGINE_VERSION
#define OU_ENGINE_VERSION ""
#endif

namespace ou::editor {
namespace fs = std::filesystem;
namespace pj = ou::project;

namespace {

fs::path gameDirOf(const EditorContext& c) { return c.gameDir.empty() && c.project ? c.project->gameDir() : c.gameDir; }

std::string defaultPackage(const EditorContext& c) { return (c.project->dir().parent_path() / (pj::readInfo(c.project->dir()).id + pj::kPackageExtension)).string(); }

// Runs `then` once the project is saved: now when clean, else after "Save and <what>" (the Ctrl+S validation can refuse).
std::string afterSave(EditorContext& c, const std::string& title, const std::string& what, std::function<void(EditorContext&)> then) {
    if (auto why = shareBlocked(c); !why.empty()) return why;
    if (!fs::exists(c.project->dir() / "project.json")) return "Save the project first (File > Save).";
    if (!c.dirty()) return then(c), "";
    c.prompt = EditorContext::Prompt{title, c.project->name() + " has unsaved changes. " + what + " uses what is saved.", "", false, {"Save and continue", "Cancel"},
                                     [then = std::move(then)](EditorContext& x, size_t b, const std::string&) {
                                         if (b == 0 && x.saveProject()) then(x);
                                     }};
    return "";
}

std::string thisGameFingerprint(const EditorContext& c) { return gameDirOf(c).empty() ? "" : pj::gameFingerprint(gameDirOf(c)); }

void doInstall(EditorContext& c, bool askAfter) {
    bool updated = false;
    pj::Info info;
    try {
        info = pj::installProject(c.project->dir(), gameDirOf(c), &updated);
    } catch (const std::exception& e) {
        return c.notify.error(std::string("Install to Game failed: ") + e.what());
    }
    const bool isActive = [&] {
        try { return fs::exists(config::defaultConfigPath()) && config::load(config::defaultConfigPath()).activeProject == info.id; } catch (...) { return false; }
    }();
    c.notify.status((updated ? "Updated the installed copy of " : "Installed ") + info.name + " (" + info.dir.string() + ")");
    if (!askAfter) return;
    const std::string id = info.id;
    if (isActive)
        c.prompt = EditorContext::Prompt{"Install to Game", info.name + " is the active project: the game now plays this version.", "", false, {"Launch the game", "Not now"},
                                         [](EditorContext& x, size_t b, const std::string&) {
                                             if (b == 0) if (const auto why = playInstalledGame(x); !why.empty()) x.notify.error(why);
                                         }};
    else
        c.prompt = EditorContext::Prompt{"Install to Game", info.name + " is installed for the game. Make it the project the game plays?", "", false,
                                         {"Make active and launch", "Make active", "Not now"}, [id](EditorContext& x, size_t b, const std::string&) {
                                             if (b > 1) return;
                                             if (const auto why = setActiveProject(x, id); !why.empty()) return x.notify.error(why);
                                             if (b == 0) if (const auto why = playInstalledGame(x); !why.empty()) x.notify.error(why);
                                         }};
}

} // namespace

std::string shareBlocked(EditorContext& c) {
    if (!c.project) return "Open a project first.";
    if (c.mode != Mode::Edit) return "Stop Play / Simulate first.";
    return "";
}

std::string installToGame(EditorContext& c) {
    return afterSave(c, "Install to Game", "Installing", [](EditorContext& x) { doInstall(x, true); });
}

std::string updateInstalled(EditorContext& c) {
    if (c.project && !pj::installedFrom(c.project->dir())) return "This project is not installed yet: use Install to Game.";
    return afterSave(c, "Update Installed Copy", "Updating", [](EditorContext& x) { doInstall(x, false); });
}

std::string exportPackage(EditorContext& c, const fs::path& file) {
    const auto write = [](EditorContext& x, fs::path f) {
        if (f.extension() != pj::kPackageExtension) f += pj::kPackageExtension;
        if (!f.is_absolute()) f = x.project->dir().parent_path() / f;
        try {
            const auto m = pj::exportPackage(x.project->dir(), f, gameDirOf(x), OU_ENGINE_VERSION, OU_EDITOR_VERSION);
            x.notify.status("Exported " + x.project->name() + ": " + std::to_string(m.files.size()) + " files to " + f.string());
        } catch (const std::exception& e) {
            x.notify.error(std::string("Export Package failed: ") + e.what());
        }
    };
    if (!file.empty()) return afterSave(c, "Export Package", "Exporting", [write, file](EditorContext& x) { write(x, file); });
    return afterSave(c, "Export Package", "Exporting", [write](EditorContext& x) {
        x.prompt = EditorContext::Prompt{"Export Package", "Write this project as one .ouproject file (anyone with the game can import it):", defaultPackage(x), true,
                                         {"Export", "Cancel"}, [write](EditorContext& y, size_t b, const std::string& text) {
                                             if (b == 0 && !text.empty()) write(y, text);
                                         }};
    });
}

std::string importPackage(EditorContext& c, const fs::path& file, const fs::path& dest, bool open) {
    const auto unpack = [](EditorContext& x, const fs::path& f, const fs::path& d, bool openIt) -> std::string {
        if (auto why = edit::newProjectProblem(d, gameDirOf(x)); !why.empty()) return why;
        try {
            const auto r = pj::importPackage(f, d, gameDirOf(x));
            x.notify.status("Imported " + r.manifest.name + " into " + d.string() + (r.warnings.empty() ? "" : " - " + r.warnings.front()));
            if (openIt) return x.openProject(d);
            x.prompt = EditorContext::Prompt{"Import Package", "Imported " + r.manifest.name + " into " + d.string() + ".", "", false, {"Open it", "Not now"},
                                             [d](EditorContext& y, size_t b, const std::string&) {
                                                 if (b == 0) y.confirmDiscard("opening the imported project", [d](EditorContext& z) {
                                                     if (const auto why = z.openProject(d); !why.empty()) z.notify.error(why);
                                                 });
                                             }};
            return "";
        } catch (const std::exception& e) {
            return std::string("Import Package failed: ") + e.what();
        }
    };
    const auto folderFor = [](EditorContext& x, const pj::Manifest& m) {
        const fs::path base = x.project ? x.project->dir().parent_path() : fs::path(std::getenv("HOME") ? std::getenv("HOME") : "/tmp") / "OpenUnderworldProjects";
        std::string n = m.name.empty() ? "project" : m.name;
        for (char& ch : n) if (ch == '/' || ch == '\\' || ch == ':') ch = '_';
        fs::path d = base / n;
        for (int i = 2; fs::exists(d); ++i) d = base / (n + "-" + std::to_string(i));
        return d.string();
    };
    if (!file.empty() && !dest.empty()) return unpack(c, file, dest, open);
    if (c.mode != Mode::Edit) return "Stop Play / Simulate first.";
    c.prompt = EditorContext::Prompt{"Import Package", "The .ouproject file to import:", file.string(), true, {"Next", "Cancel"},
                                     [unpack, folderFor](EditorContext& x, size_t b, const std::string& text) {
                                         if (b != 0 || text.empty()) return;
                                         pj::Manifest m;
                                         try { m = pj::inspectPackage(text); } catch (const std::exception& e) { return x.notify.error(std::string("Import Package failed: ") + e.what()); }
                                         std::string msg = m.name + (m.author.empty() ? "" : " by " + m.author) + ", " + std::to_string(m.files.size()) + " files. New project folder:";
                                         if (const auto mine = thisGameFingerprint(x); !mine.empty() && !m.gameFingerprint.empty() && mine != m.gameFingerprint)
                                             msg += "\n(Made for a different copy of the game data: levels may not match.)";
                                         const fs::path pkg = text;
                                         x.prompt = EditorContext::Prompt{"Import Package: folder", msg, folderFor(x, m), true, {"Import", "Cancel"},
                                                                          [unpack, pkg](EditorContext& y, size_t b2, const std::string& dir) {
                                                                              if (b2 != 0 || dir.empty()) return;
                                                                              if (const auto why = unpack(y, pkg, dir, false); !why.empty()) y.notify.error(why);
                                                                          }};
                                     }};
    return "";
}

std::string setActiveProject(EditorContext&, const std::string& id) {
    try {
        const fs::path path = config::defaultConfigPath();
        config::Config base = fs::exists(path) ? config::load(path) : config::Config{}, edited = base;
        if (!id.empty() && !pj::activeDir(id)) return "No installed project " + id;
        edited.activeProject = id;
        config::saveChanges(path, base, edited);
        return "";
    } catch (const std::exception& e) {
        return std::string("The game's config could not be written: ") + e.what();
    }
}

void registerProjectShareCommands(CommandRegistry& r) {
    const auto run = [](std::string (*fn)(EditorContext&)) { return [fn](EditorContext& c) { if (const auto why = fn(c); !why.empty()) c.notify.error(why); }; };
    r.add({"file.install-to-game", "Install to Game…", "File", ImGuiKey_None,
           "Copies this project into the game's own list of projects (validating and saving first), so the game launcher can play it without the editor. Then offers to make it the active project and start the game.",
           shareBlocked, run(installToGame)});
    r.add({"file.update-installed", "Update Installed Copy", "File", ImGuiKey_None,
           "Replaces the game's installed copy of this project with the current saved state.",
           [](EditorContext& c) { return c.project && !pj::installedFrom(c.project->dir()) ? std::string("Not installed yet: use Install to Game.") : shareBlocked(c); }, run(updateInstalled)});
    r.add({"file.export-package", "Export Package…", "File", ImGuiKey_None,
           "Writes this project as one .ouproject file to share: its levels, graphs, assets and a screenshot, with a manifest and checksums.",
           shareBlocked, [](EditorContext& c) { if (const auto why = exportPackage(c, {}); !why.empty()) c.notify.error(why); }});
    r.add({"file.import-package", "Import Package…", "File", ImGuiKey_None,
           "Unpacks a .ouproject file into a new project folder (never into the game folder) and offers to open it.",
           [](EditorContext& c) { return c.mode != Mode::Edit ? std::string("Stop Play / Simulate first.") : std::string(); },
           [](EditorContext& c) { if (const auto why = importPackage(c); !why.empty()) c.notify.error(why); }});
    r.add({"play.installed-game", "Launch Game (its project choice)", "Play", ImGuiKey_None,
           "Starts the game the way its launcher does: with the game's own config, so the active (installed) project, if any.",
           [](EditorContext& c) { return c.gameWin && c.gameWin->state == GameWindow::State::Running ? std::string("The game is running: Stop Game first.") : std::string(); },
           run(playInstalledGame)});
}

} // namespace ou::editor
