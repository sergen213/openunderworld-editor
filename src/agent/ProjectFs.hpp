// The agent's only file access (docs/agent.md): list / read / write confined to the open project folder. A path is
// project-relative, walked one component at a time with openat(O_NOFOLLOW), so ".." , absolute paths, symlinks anywhere
// on the way and races between check and use cannot lead outside the folder. Project documents the editor owns
// (project.json, levels/, autosaves, caches) cannot be written; files that commonly hold secrets cannot be read.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ou::agent {

class ProjectFs {
public:
    static constexpr size_t kMaxRead = 256 * 1024, kMaxWrite = 1024 * 1024;

    explicit ProjectFs(std::filesystem::path root) : root_(std::move(root)) {}

    struct Entry {
        std::string name; // relative to the listed folder
        bool dir = false;
        uint64_t size = 0;
    };
    struct Listing {
        std::string error; // "" = ok
        std::vector<Entry> entries;
    };
    struct Text {
        std::string error;
        std::string text;
        bool truncated = false; // the file is longer than `limit`
        uint64_t size = 0;
    };

    // "" = the path is a plain project-relative path (no "..", not absolute, no NUL, no empty / "." components).
    static std::string lexicalProblem(const std::string& rel);
    // "" = the editor's own documents / caches (project.json, levels/..., .autosave/, .cache/, *.bak, .git/): never written.
    static std::string writeProtected(const std::string& rel);
    // "" = may be read (not .git/, .env*, keys, credentials ...).
    static std::string readProtected(const std::string& rel);

    Listing list(const std::string& rel, size_t limit = 500) const; // "" lists the project folder
    Text read(const std::string& rel, size_t limit = kMaxRead) const;
    // Creates missing folders. `overwrite` false: an existing file is an error. Returns "" or the error.
    std::string write(const std::string& rel, const std::string& text, bool overwrite) const;
    bool exists(const std::string& rel) const; // a regular file (or folder) there (no symlink followed)

    // `rel` as a path under the root for tools that take paths (imports): the lexical checks and that nothing on the way is
    // a symlink. "" error = ok.
    std::string checkedPath(const std::string& rel, std::filesystem::path& out) const;
    const std::filesystem::path& root() const { return root_; }

private:
    std::filesystem::path root_;
};

} // namespace ou::agent
