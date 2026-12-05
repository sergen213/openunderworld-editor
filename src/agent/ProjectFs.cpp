#include "agent/ProjectFs.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <utility>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ou::agent {
namespace {

struct Fd {
    int fd = -1;
    Fd() = default;
    explicit Fd(int f) : fd(f) {}
    Fd(Fd&& o) noexcept : fd(std::exchange(o.fd, -1)) {}
    Fd& operator=(Fd&& o) noexcept { return std::swap(fd, o.fd), *this; }
    ~Fd() { if (fd >= 0) ::close(fd); }
    explicit operator bool() const { return fd >= 0; }
};

std::vector<std::string> components(const std::string& rel) {
    std::vector<std::string> out;
    size_t at = 0;
    while (at <= rel.size()) {
        const size_t slash = rel.find('/', at);
        const size_t end = slash == std::string::npos ? rel.size() : slash;
        if (end > at) out.push_back(rel.substr(at, end - at));
        if (slash == std::string::npos) break;
        at = slash + 1;
    }
    return out;
}

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Opens the folder of `parts` (all of them when `all`, else all but the last) under the root, never following a link.
// `create`: missing folders are made. error: "" or why.
Fd openDir(const std::filesystem::path& root, const std::vector<std::string>& parts, size_t count, bool create, std::string& error) {
    Fd dir(::open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (!dir) return error = "the project folder cannot be opened: " + std::string(std::strerror(errno)), Fd{};
    for (size_t i = 0; i < count; ++i) {
        if (create) ::mkdirat(dir.fd, parts[i].c_str(), 0755); // exists already is fine: the open decides
        Fd next(::openat(dir.fd, parts[i].c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
        if (!next) return error = errno == ELOOP || errno == ENOTDIR ? "'" + parts[i] + "' is not a plain folder inside the project (links are not followed)"
                                  : "cannot open '" + parts[i] + "': " + std::strerror(errno), Fd{};
        dir = std::move(next);
    }
    return dir;
}

} // namespace

std::string ProjectFs::lexicalProblem(const std::string& rel) {
    if (rel.find('\0') != std::string::npos) return "the path has a NUL byte";
    if (!rel.empty() && rel[0] == '/') return "paths are relative to the project folder";
    if (rel.find('\\') != std::string::npos) return "use '/' in paths";
    if (rel.size() > 1024) return "the path is too long";
    for (const auto& c : components(rel))
        if (c == ".." || c == ".") return "'.' and '..' are not allowed in paths";
    return "";
}

std::string ProjectFs::writeProtected(const std::string& rel) {
    const auto parts = components(rel);
    if (parts.empty()) return "the project folder itself";
    const std::string first = lower(parts[0]), last = lower(parts.back());
    if (parts.size() == 1 && (first == "project.json" || first == "project.json.bak")) return "project.json is the editor's: use the editor's own commands";
    for (const char* dir : {"levels", ".autosave", ".cache", ".git", ".oueditor"})
        if (first == dir) return "'" + parts[0] + "/' belongs to the editor: change levels with the editor's commands";
    if (last.ends_with(".bak") || last.ends_with(".tmp")) return "backup / temporary files belong to the editor";
    return "";
}

std::string ProjectFs::readProtected(const std::string& rel) {
    for (const auto& p : components(rel)) {
        const std::string l = lower(p);
        if (l == ".git" || l == ".ssh" || l == ".gnupg" || l == ".aws" || l == ".netrc" || l == ".npmrc" || l == ".pypirc" || l == ".autosave" || l == ".oueditor")
            return "'" + p + "' is not readable by the agent";
        if (l.starts_with(".env") || l.ends_with(".pem") || l.ends_with(".key") || l.ends_with(".p12") || l.ends_with(".pfx") || l.starts_with("id_rsa") ||
            l.starts_with("id_ed25519") || l.find("credential") != std::string::npos || l.find("secret") != std::string::npos || l.find("token") != std::string::npos)
            return "'" + p + "' looks like a secret and is not readable by the agent";
    }
    return "";
}

std::string ProjectFs::checkedPath(const std::string& rel, std::filesystem::path& out) const {
    if (auto why = lexicalProblem(rel); !why.empty()) return why;
    const auto parts = components(rel);
    std::string error;
    if (parts.size() > 1) openDir(root_, parts, parts.size() - 1, false, error);
    if (!error.empty()) return error;
    if (!parts.empty()) { // the last component must not be a link either (it may be absent)
        Fd dir = openDir(root_, parts, parts.size() - 1, false, error);
        struct stat st{};
        if (dir && ::fstatat(dir.fd, parts.back().c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(st.st_mode)) return "'" + parts.back() + "' is a link";
    }
    out = root_ / rel;
    return "";
}

ProjectFs::Listing ProjectFs::list(const std::string& rel, size_t limit) const {
    Listing r;
    if (r.error = lexicalProblem(rel); !r.error.empty()) return r;
    const auto parts = components(rel);
    Fd dir = openDir(root_, parts, parts.size(), false, r.error);
    if (!dir) return r;
    DIR* d = ::fdopendir(::dup(dir.fd));
    if (!d) return r.error = std::strerror(errno), r;
    while (const dirent* e = ::readdir(d)) {
        const std::string name = e->d_name;
        if (name == "." || name == "..") continue;
        struct stat st{};
        if (::fstatat(dir.fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 || S_ISLNK(st.st_mode)) continue; // links are not shown
        if (!readProtected(rel.empty() ? name : rel + "/" + name).empty()) continue;
        r.entries.push_back({name, S_ISDIR(st.st_mode), S_ISREG(st.st_mode) ? uint64_t(st.st_size) : 0});
    }
    ::closedir(d);
    std::ranges::sort(r.entries, [](const Entry& a, const Entry& b) { return a.dir != b.dir ? a.dir : a.name < b.name; });
    if (r.entries.size() > limit) r.entries.resize(limit);
    return r;
}

ProjectFs::Text ProjectFs::read(const std::string& rel, size_t limit) const {
    Text t;
    if (t.error = lexicalProblem(rel); !t.error.empty()) return t;
    if (t.error = readProtected(rel); !t.error.empty()) return t;
    const auto parts = components(rel);
    if (parts.empty()) return t.error = "that is the project folder: use list", t;
    Fd dir = openDir(root_, parts, parts.size() - 1, false, t.error);
    if (!dir) return t;
    Fd f(::openat(dir.fd, parts.back().c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK));
    if (!f) return t.error = errno == ELOOP ? "'" + parts.back() + "' is a link" : "cannot open '" + rel + "': " + std::strerror(errno), t;
    struct stat st{};
    if (::fstat(f.fd, &st) != 0 || !S_ISREG(st.st_mode)) return t.error = "'" + rel + "' is not a regular file", t;
    t.size = uint64_t(st.st_size);
    t.text.resize(std::min<uint64_t>(t.size, limit));
    size_t got = 0;
    while (got < t.text.size()) {
        const ssize_t n = ::read(f.fd, t.text.data() + got, t.text.size() - got);
        if (n <= 0) break;
        got += size_t(n);
    }
    t.text.resize(got);
    t.truncated = t.size > got;
    return t;
}

bool ProjectFs::exists(const std::string& rel) const {
    if (!lexicalProblem(rel).empty()) return false;
    const auto parts = components(rel);
    if (parts.empty()) return true;
    std::string error;
    Fd dir = openDir(root_, parts, parts.size() - 1, false, error);
    struct stat st{};
    return dir && ::fstatat(dir.fd, parts.back().c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 && !S_ISLNK(st.st_mode);
}

std::string ProjectFs::write(const std::string& rel, const std::string& text, bool overwrite) const {
    if (auto why = lexicalProblem(rel); !why.empty()) return why;
    if (auto why = writeProtected(rel); !why.empty()) return why;
    if (text.size() > kMaxWrite) return "the file is larger than " + std::to_string(kMaxWrite) + " bytes";
    const auto parts = components(rel);
    std::string error;
    Fd dir = openDir(root_, parts, parts.size() - 1, true, error);
    if (!dir) return error;
    const std::string& name = parts.back();
    struct stat st{};
    const bool had = ::fstatat(dir.fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0;
    if (had && S_ISLNK(st.st_mode)) return "'" + name + "' is a link";
    if (had && !S_ISREG(st.st_mode)) return "'" + name + "' is not a regular file";
    if (had && !overwrite) return "'" + rel + "' exists";
    // temp file beside it, then renamed over: a reader never sees half a file
    const std::string tmp = "." + name + ".agent-tmp";
    Fd f(::openat(dir.fd, tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644));
    if (!f) return "cannot write '" + rel + "': " + std::strerror(errno);
    size_t put = 0;
    while (put < text.size()) {
        const ssize_t n = ::write(f.fd, text.data() + put, text.size() - put);
        if (n <= 0) {
            const std::string why = std::strerror(errno);
            ::unlinkat(dir.fd, tmp.c_str(), 0);
            return "cannot write '" + rel + "': " + why;
        }
        put += size_t(n);
    }
    ::fsync(f.fd);
    if (::renameat(dir.fd, tmp.c_str(), dir.fd, name.c_str()) != 0) {
        const std::string why = std::strerror(errno);
        ::unlinkat(dir.fd, tmp.c_str(), 0);
        return "cannot write '" + rel + "': " + why;
    }
    return "";
}

} // namespace ou::agent
