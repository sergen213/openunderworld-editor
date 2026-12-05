#include "agent/Socket.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

namespace ou::agent {

bool LineReader::readLine(std::string& line, size_t max, int timeoutMs) {
    tooLong = timedOut = false;
    for (;;) {
        if (const size_t nl = buf_.find('\n'); nl != std::string::npos) {
            line.assign(buf_, 0, nl);
            buf_.erase(0, nl + 1);
            return true;
        }
        if (buf_.size() > max) return tooLong = true, false;
        pollfd p{fd_, POLLIN, 0};
        const int r = ::poll(&p, 1, timeoutMs);
        if (r == 0) return timedOut = true, false;
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        char chunk[16384];
        const ssize_t n = ::read(fd_, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        buf_.append(chunk, size_t(n));
    }
}

bool writeAll(int fd, const std::string& data) {
    size_t put = 0;
    while (put < data.size()) {
        const ssize_t n = ::send(fd, data.data() + put, data.size() - put, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        put += size_t(n);
    }
    return true;
}

std::string randomToken() {
    unsigned char b[32];
    FILE* f = std::fopen("/dev/urandom", "rb");
    if (!f || std::fread(b, 1, sizeof b, f) != sizeof b) {
        if (f) std::fclose(f);
        std::fprintf(stderr, "ou-editor: error: no random bytes for the agent token\n");
        std::abort(); // a guessable token would be worse than no bridge
    }
    std::fclose(f);
    static const char hex[] = "0123456789abcdef";
    std::string s;
    for (unsigned char c : b) s += hex[c >> 4], s += hex[c & 15];
    return s;
}

bool tokenEquals(const std::string& a, const std::string& b) {
    unsigned diff = unsigned(a.size() != b.size());
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) diff |= unsigned(uint8_t(a[i]) ^ uint8_t(b[i]));
    return diff == 0;
}

namespace {

// A folder only this user can use: made 0700 when missing, refused when it belongs to someone else or is a link.
std::string privateDir(const std::string& dir) {
    ::mkdir(dir.c_str(), 0700);
    struct stat st{};
    if (::lstat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return dir + " is not a folder";
    if (st.st_uid != ::getuid()) return dir + " belongs to another user";
    if ((st.st_mode & 077) != 0 && ::chmod(dir.c_str(), 0700) != 0) return dir + " is accessible to others";
    return "";
}

} // namespace

std::string Listener::start(const std::string& token, Serve serve, const std::string& runtimeDir) {
    if (listenFd_ >= 0) return "already listening";
    std::string base = runtimeDir;
    if (base.empty())
        if (const char* x = std::getenv("XDG_RUNTIME_DIR"); x && x[0] == '/') base = x;
    if (base.empty()) base = "/tmp";
    dir_ = base == "/tmp" ? "/tmp/ou-editor-" + std::to_string(::getuid()) : base + "/ou-editor";
    if (auto why = privateDir(dir_); !why.empty()) return why;
    path_ = dir_ + "/agent-" + std::to_string(::getpid()) + "-" + randomToken().substr(0, 8) + ".sock";
    if (path_.size() >= sizeof(sockaddr_un::sun_path)) return "the socket path is too long: " + path_;
    token_ = token, serve_ = std::move(serve);
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return std::string("socket: ") + std::strerror(errno);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, path_.c_str(), path_.size() + 1);
    const mode_t old = ::umask(0177); // the socket file is born 0600
    const int bound = ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr);
    ::umask(old);
    if (bound != 0 || ::chmod(path_.c_str(), 0600) != 0 || ::listen(fd, 8) != 0) {
        const std::string why = std::strerror(errno);
        ::close(fd), ::unlink(path_.c_str());
        return "cannot listen on " + path_ + ": " + why;
    }
    listenFd_ = fd;
    stopping_ = false;
    accept_ = std::thread([this] { acceptLoop(); });
    return "";
}

void Listener::acceptLoop() {
    while (!stopping_) {
        pollfd p{listenFd_, POLLIN, 0};
        if (::poll(&p, 1, 200) <= 0) continue;
        const int c = ::accept4(listenFd_, nullptr, nullptr, SOCK_CLOEXEC);
        if (c < 0) continue;
        ucred cred{};
        socklen_t len = sizeof cred;
        if (::getsockopt(c, SOL_SOCKET, SO_PEERCRED, &cred, &len) != 0 || cred.uid != ::getuid()) {
            ++refused_;
            ::close(c);
            continue;
        }
        std::lock_guard lock(mutex_);
        std::erase_if(conns_, [](std::unique_ptr<Conn>& cn) { // finished connection threads (fd -1) are joined here
            if (cn->fd >= 0) return false;
            if (cn->thread.joinable()) cn->thread.join();
            return true;
        });
        if (conns_.size() >= 8) {
            ++refused_;
            ::close(c);
            continue;
        }
        conns_.push_back(std::make_unique<Conn>());
        Conn& cn = *conns_.back();
        cn.fd = c;
        cn.thread = std::thread([this, c, &cn] {
            // the hello line: {"hello":"ou-agent","token":"..."} within 5 s
            LineReader in(c);
            std::string line;
            bool ok = false;
            if (in.readLine(line, 512, 5000)) {
                const auto j = nlohmann::json::parse(line, nullptr, false);
                ok = j.is_object() && j.value("hello", "") == "ou-agent" && j.contains("token") && j["token"].is_string() &&
                     tokenEquals(j["token"].get<std::string>(), token_);
            }
            if (!ok) {
                ++refused_;
            } else {
                ++live_;
                writeAll(c, "{\"hello\":\"ou-agent\",\"ok\":true}\n");
                serve_(c);
                --live_;
            }
            std::lock_guard l(mutex_); // closed under the lock: stop() never shuts down a reused descriptor
            ::shutdown(c, SHUT_RDWR);
            ::close(c);
            cn.fd = -1; // after this the accept loop may join the thread
        });
    }
}

void Listener::stop() {
    if (listenFd_ < 0) return;
    stopping_ = true;
    if (accept_.joinable()) accept_.join();
    ::close(listenFd_);
    listenFd_ = -1;
    ::unlink(path_.c_str());
    std::vector<std::unique_ptr<Conn>> conns;
    {
        std::lock_guard lock(mutex_);
        for (auto& c : conns_)
            if (c->fd >= 0) ::shutdown(c->fd, SHUT_RDWR); // unblocks the connection's reads
        conns.swap(conns_);
    }
    for (auto& c : conns)
        if (c->thread.joinable()) c->thread.join();
}

int connectAndAuth(const std::string& path, const std::string& token, std::string& error) {
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return error = std::strerror(errno), -1;
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (path.size() >= sizeof addr.sun_path) return ::close(fd), error = "socket path too long", -1;
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
        error = "cannot connect to " + path + ": " + std::strerror(errno);
        ::close(fd);
        return -1;
    }
    nlohmann::json hello{{"hello", "ou-agent"}, {"token", token}};
    LineReader in(fd);
    std::string reply;
    if (!writeAll(fd, hello.dump() + "\n") || !in.readLine(reply, 4096, 5000)) {
        error = "the editor refused the connection (wrong token, or the agent session ended)";
        ::close(fd);
        return -1;
    }
    return fd;
}

} // namespace ou::agent
