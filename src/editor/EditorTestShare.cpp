// Editor-test steps and probes for Install to Game and packages (EditorTest.hpp; docs/packages.md).
#include "editor/ProjectShare.hpp"
#include "editor/TestModule.hpp"
#include "project/Package.hpp"
#include "config/Config.hpp"

namespace ou::editor {
namespace {

namespace pj = ou::project;
namespace fs = std::filesystem;

std::optional<std::string> shareStep(EditorContext& c, const std::string& d, const nlohmann::json& s) {
    if (d == "share-install") return s.value("update", false) ? updateInstalled(c) : installToGame(c);
    if (d == "share-export") return exportPackage(c, s.value("file", std::string()));
    if (d == "share-import") return importPackage(c, s.value("file", std::string()), s.value("dest", std::string()), s.value("open", false));
    if (d == "share-active") return setActiveProject(c, s.value("id", std::string()));
    if (d == "share-game") return playInstalledGame(c);
    return std::nullopt;
}

std::optional<nlohmann::json> shareProbe(EditorContext& c, const std::string& name) {
    if (!name.starts_with("share.")) return std::nullopt;
    if (name == "share.installed") { // the installed ids, comma separated
        std::string out;
        for (const auto& i : pj::installed()) out += (out.empty() ? "" : ",") + i.id;
        return out;
    }
    if (name == "share.installedDir") { // the first installed project's folder
        const auto l = pj::installed();
        return l.empty() ? std::string() : l.front().dir.string();
    }
    if (name == "share.active") {
        try { return fs::exists(config::defaultConfigPath()) ? config::load(config::defaultConfigPath()).activeProject : std::string(); } catch (...) { return std::string("?"); }
    }
    if (name.starts_with("share.exists:")) return fs::exists(name.substr(13)); // relative to the scenario's folder
    if (name.starts_with("share.package:")) { // "<name>:<files>" of a package, or "error: why"
        try {
            const auto m = pj::inspectPackage(name.substr(14));
            return m.name + ":" + std::to_string(m.files.size());
        } catch (const std::exception& e) { return std::string("error: ") + e.what(); }
    }
    if (name == "share.isInstalled") return c.project && pj::installedFrom(c.project->dir()).has_value();
    return std::nullopt;
}

const TestModuleRegistration kModule{{.name = "share", .order = 160, .steps = {"share-install", "share-export", "share-import", "share-active", "share-game"},
                                      .step = shareStep, .probe = shareProbe}};

} // namespace
} // namespace ou::editor
