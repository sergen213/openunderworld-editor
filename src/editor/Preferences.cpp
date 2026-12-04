#include "editor/Preferences.hpp"
#include "edit/Project.hpp" // writeAtomic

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

void Preferences::save() const {
    if (path_.empty()) return; // never loaded
    try { // tmp + fsync + verify + rename, the previous file kept as .bak (a crash mid-save loses nothing)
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

} // namespace ou::editor
