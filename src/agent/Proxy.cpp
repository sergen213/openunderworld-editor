#include "agent/Proxy.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>

#include <poll.h>
#include <unistd.h>

#include "agent/Socket.hpp"

namespace ou::agent {

int runStdioProxy() {
    const char* path = std::getenv("OU_AGENT_SOCKET");
    const char* token = std::getenv("OU_AGENT_TOKEN");
    if (!path || !token) {
        std::fprintf(stderr, "ou-editor --agent-bridge-stdio: OU_AGENT_SOCKET and OU_AGENT_TOKEN are not set (the editor's agent session sets them)\n");
        return 2;
    }
    std::string error;
    const int fd = connectAndAuth(path, token, error);
    if (fd < 0) {
        std::fprintf(stderr, "ou-editor --agent-bridge-stdio: %s\n", error.c_str());
        return 2;
    }
    for (;;) {
        pollfd p[2] = {{0, POLLIN, 0}, {fd, POLLIN, 0}};
        if (::poll(p, 2, -1) < 0) {
            if (errno == EINTR) continue;
            return 1;
        }
        char buf[65536];
        if (p[1].revents & (POLLIN | POLLHUP | POLLERR)) { // the editor first: its output before a closing stdin is still wanted
            const ssize_t n = ::read(fd, buf, sizeof buf);
            if (n <= 0) return 0;
            for (ssize_t put = 0; put < n;) {
                const ssize_t w = ::write(1, buf + put, size_t(n - put));
                if (w <= 0) return 0;
                put += w;
            }
        }
        if (p[0].revents & (POLLIN | POLLHUP)) {
            const ssize_t n = ::read(0, buf, sizeof buf);
            if (n <= 0) return 0;
            if (!writeAll(fd, std::string(buf, size_t(n)))) return 0;
        }
    }
}

} // namespace ou::agent
