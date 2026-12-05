// Local-only transport (docs/agent.md): a Unix domain socket under $XDG_RUNTIME_DIR (a 0700 folder; the socket 0600;
// only connections of the same user are served) and a random per-session token that the first line of every connection
// must carry. Never a TCP port. Lines of JSON, one message per line.
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ou::agent {

// Reads '\n'-terminated lines from a descriptor.
class LineReader {
public:
    explicit LineReader(int fd) : fd_(fd) {}
    // false: end of stream / error / a line longer than `max` (then `tooLong`). Blocks; `timeoutMs` < 0 waits forever,
    // else gives up (returns false, timedOut) when no data comes in that time.
    bool readLine(std::string& line, size_t max, int timeoutMs = -1);
    bool tooLong = false, timedOut = false;

private:
    int fd_;
    std::string buf_;
};

bool writeAll(int fd, const std::string& data); // false: the peer is gone

// A new random token (64 hex characters).
std::string randomToken();
// Constant-time comparison.
bool tokenEquals(const std::string& a, const std::string& b);

class Listener {
public:
    using Serve = std::function<void(int fd)>; // an authenticated connection; runs on its own thread; the fd is closed after
    Listener() = default;
    ~Listener() { stop(); }
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    // Binds a fresh socket. "" = listening; else why not. `runtimeDir` empty: $XDG_RUNTIME_DIR, else /tmp/ou-editor-<uid>.
    std::string start(const std::string& token, Serve serve, const std::string& runtimeDir = "");
    void stop(); // closes, removes the socket file, joins every connection thread (their fds are shut down first)
    const std::string& path() const { return path_; }
    bool running() const { return listenFd_ >= 0; }
    int connections() const { return live_; }
    int refused() const { return refused_; } // connections turned away (wrong token, other user, malformed hello)

private:
    void acceptLoop();
    int listenFd_ = -1;
    std::string path_, dir_, token_;
    Serve serve_;
    std::thread accept_;
    std::mutex mutex_;
    struct Conn {
        std::thread thread;
        int fd = -1;
    };
    std::vector<std::unique_ptr<Conn>> conns_;
    std::atomic<int> live_{0}, refused_{0};
    std::atomic<bool> stopping_{false};
};

// Connects to a Listener and sends the token. Returns the fd (>= 0) or -1 with `error`.
int connectAndAuth(const std::string& path, const std::string& token, std::string& error);

} // namespace ou::agent
