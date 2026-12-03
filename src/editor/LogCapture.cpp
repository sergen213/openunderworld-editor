#include "editor/LogCapture.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>

#include <fcntl.h>
#include <unistd.h>

namespace ou::editor {

Severity severityOf(const std::string& line) {
    std::string l(line);
    std::ranges::transform(l, l.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    for (const char* w : {"error", "failed", "cannot", "fatal", "[vk error]", "unavailable"})
        if (l.find(w) != std::string::npos) return Severity::Error;
    for (const char* w : {"warning", "missing", "not in bigfile", "skipping"})
        if (l.find(w) != std::string::npos) return Severity::Warning;
    return Severity::Info;
}

bool LogCapture::start() {
    if (pipeRead_ >= 0) return true;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0) return false;
    std::fflush(stderr);
    savedStderr_ = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
    if (savedStderr_ < 0 || dup2(fds[1], STDERR_FILENO) < 0) {
        close(fds[0]), close(fds[1]);
        if (savedStderr_ >= 0) close(savedStderr_), savedStderr_ = -1;
        return false;
    }
    close(fds[1]); // fd 2 is now the only write end: restoring it in stop() ends the reader
    pipeRead_ = fds[0];
    reader_ = std::thread([this] { read(); });
    return true;
}

void LogCapture::stop() {
    if (pipeRead_ < 0) return;
    std::fflush(stderr);
    dup2(savedStderr_, STDERR_FILENO); // closes the pipe's write end: the reader sees EOF
    reader_.join();
    close(pipeRead_), close(savedStderr_);
    pipeRead_ = savedStderr_ = -1;
}

void LogCapture::read() {
    std::string partial;
    char buf[4096];
    for (;;) {
        const ssize_t n = ::read(pipeRead_, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        for (ssize_t off = 0; off < n;) { // echo: the terminal / ctest log still gets everything
            const ssize_t w = ::write(savedStderr_, buf + off, size_t(n - off));
            if (w <= 0) break;
            off += w;
        }
        partial.append(buf, size_t(n));
        for (size_t nl; (nl = partial.find('\n')) != std::string::npos; partial.erase(0, nl + 1)) add(partial.substr(0, nl));
    }
    if (!partial.empty()) add(std::move(partial));
}

void LogCapture::add(std::string text) {
    const Severity s = severityOf(text);
    const std::lock_guard lock(mutex_);
    lines_.push_back({std::move(text), s});
    ++total_, ++counts_[size_t(s)];
    if (lines_.size() > kKeep) lines_.pop_front();
}

std::array<size_t, 3> LogCapture::counts() const {
    const std::lock_guard lock(mutex_);
    return counts_;
}

void LogCapture::resetCounts() {
    const std::lock_guard lock(mutex_);
    counts_ = {};
}

size_t LogCapture::fetch(size_t from, std::vector<LogLine>& out) const {
    const std::lock_guard lock(mutex_);
    const size_t first = total_ - lines_.size();
    for (size_t i = std::max(from, first); i < total_; ++i) out.push_back(lines_[i - first]);
    return total_;
}

} // namespace ou::editor
