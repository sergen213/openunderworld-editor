// The editor's preferences: $XDG_CONFIG_HOME/openunderworld-editor/editor.json (absolute XDG_CONFIG_HOME only: the spec
// ignores a relative one), next to Dear ImGui's imgui.ini. A JSON object read at start and written atomically at exit;
// the services and panels read and write their own keys ("panels/<id>", "cameraSpeed", "timeScale").
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace ou::editor {

class Preferences {
public:
    static std::filesystem::path configDir(); // made by load()
    // The editor's game settings: an ou::config file (game directory, renderer, window, graphics, controls) that
    // ou-editor-launcher writes and ou-editor reads (--config) when none is given. Never the game's own config.json.
    static std::filesystem::path gameConfigPath() { return configDir() / "config.json"; }

    void load(); // a missing file = defaults; a malformed one warns and uses defaults
    // Atomic. The recent-project list is merged: the one on disk now with this instance's touch / forget operations
    // since its last save, so the launcher's and other editors' changes made meanwhile are kept.
    void save();
    const std::filesystem::path& path() const { return path_; }

    // The value at a JSON pointer ("/panels/Log"), `fallback` when absent or of another type.
    template <class T> T get(const std::string& pointer, T fallback) const {
        try {
            const auto p = nlohmann::json::json_pointer(pointer);
            return data_.contains(p) ? data_.at(p).get<T>() : fallback;
        } catch (const nlohmann::json::exception&) {
            return fallback;
        }
    }
    void set(const std::string& pointer, nlohmann::json value) { data_[nlohmann::json::json_pointer(pointer)] = std::move(value); }

    // A most-recent-first list of ids at `pointer` ("/recent/levels", "/content/recent"); touchRecent moves `id` to the
    // front, keeping `keep`.
    std::vector<std::string> recent(const std::string& pointer) const { return get(pointer, std::vector<std::string>{}); }
    void touchRecent(const std::string& pointer, const std::string& id, size_t keep = 20);

    // Recent projects (File > Recent Projects, the launcher's project browser): directories most recent first (20 kept),
    // and when each was last opened (seconds since the epoch; 0 = unknown, e.g. listed before the launcher existed).
    static constexpr const char* kRecentProjects = "/recentProjects";
    void touchProject(const std::string& dir); // to the front, opened now
    void forgetProject(const std::string& dir);
    int64_t projectOpened(const std::string& dir) const;

private:
    std::filesystem::path path_;
    nlohmann::json data_ = nlohmann::json::object();
    std::vector<std::pair<std::string, int64_t>> projectOps_; // touch (time) / forget (0) since the last save
};

} // namespace ou::editor
