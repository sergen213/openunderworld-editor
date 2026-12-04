#include "editor/Preferences.hpp"
#include "edit/Project.hpp" // writeAtomic

#include <algorithm>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace ou::editor {

std::filesystem::path Preferences::configDir() {
    const char* x = std::getenv("XDG_CONFIG_HOME");
    if (x && *x == '/') return std::filesystem::path(x) / "openunderworld-editor";
    const char* home = std::getenv("HOME");
    return std::filesystem::path(home ? home : ".") / ".config" / "openunderworld-editor";
}

void Preferences::load() {
    std::error_code ec;
    std::filesystem::create_directories(configDir(), ec);
    path_ = configDir() / "editor.json";
    std::ifstream in(path_);
    if (!in) return;
    try {
        auto j = nlohmann::json::parse(in);
        if (!j.is_object()) throw std::runtime_error("not a JSON object");
        data_ = std::move(j);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ou-editor: warning: %s: %s (defaults used)\n", path_.c_str(), e.what());
    }
}

namespace {

constexpr const char* kProjectTimes = "recentProjectTimes"; // {dir: seconds since the epoch}
constexpr const char* kProjects = "recentProjects";
constexpr size_t kKeepProjects = 20;

// One touch (time > 0: to the front, opened then) or forget (time 0) of `dir` on a preferences object's project list.
void applyProject(nlohmann::json& data, const std::string& dir, int64_t time) {
    auto list = data.contains(kProjects) && data[kProjects].is_array() ? data[kProjects].get<std::vector<std::string>>() : std::vector<std::string>{};
    auto times = data.contains(kProjectTimes) && data[kProjectTimes].is_object() ? data[kProjectTimes] : nlohmann::json::object();
    std::erase(list, dir);
    if (time) list.insert(list.begin(), dir), times[dir] = time;
    if (list.size() > kKeepProjects) list.resize(kKeepProjects);
    for (auto it = times.begin(); it != times.end();) // only the listed ones keep a time
        it = std::ranges::find(list, it.key()) == list.end() ? times.erase(it) : std::next(it);
    data[kProjects] = list, data[kProjectTimes] = times;
}

} // namespace

void Preferences::save() {
    if (path_.empty()) return; // never loaded
    try {
        // The project list is shared with ou-editor-launcher and other editors: the list on disk now, with this
        // instance's touches and forgets since its last save applied, so a change another program saved is kept.
        nlohmann::json disk = nlohmann::json::object();
        if (std::ifstream in(path_); in) {
            auto j = nlohmann::json::parse(in, nullptr, false);
            if (j.is_object()) disk = std::move(j);
        }
        if (!disk.contains(kProjects)) // nothing shared on disk yet: ours (operations already applied, they replay idempotently)
            disk[kProjects] = data_.value(kProjects, nlohmann::json::array()), disk[kProjectTimes] = data_.value(kProjectTimes, nlohmann::json::object());
        for (const auto& [dir, time] : projectOps_) applyProject(disk, dir, time);
        data_[kProjects] = disk[kProjects], data_[kProjectTimes] = disk.value(kProjectTimes, nlohmann::json::object());
        projectOps_.clear();
        // tmp + fsync + verify + rename, the previous file kept as .bak (a crash mid-save loses nothing)
        edit::writeAtomic(path_, data_.dump(2) + "\n");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ou-editor: warning: cannot write %s: %s\n", path_.c_str(), e.what());
    }
}

void Preferences::touchRecent(const std::string& pointer, const std::string& id, size_t keep) {
    auto r = recent(pointer);
    std::erase(r, id);
    r.insert(r.begin(), id);
    if (r.size() > keep) r.resize(keep);
    set(pointer, r);
}

void Preferences::touchProject(const std::string& dir) {
    const int64_t now = std::max<int64_t>(1, std::time(nullptr));
    applyProject(data_, dir, now);
    projectOps_.emplace_back(dir, now);
}

void Preferences::forgetProject(const std::string& dir) {
    applyProject(data_, dir, 0);
    projectOps_.emplace_back(dir, 0);
}

int64_t Preferences::projectOpened(const std::string& dir) const {
    const auto times = get(std::string("/") + kProjectTimes, nlohmann::json::object());
    const auto it = times.find(dir);
    return it != times.end() && it->is_number_integer() ? it->get<int64_t>() : 0;
}

} // namespace ou::editor
