#include "agent/Session.hpp"

#include "agent/Harness.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>

extern char** environ;

namespace ou::agent {

using Json = nlohmann::json;

std::vector<std::string> splitArgs(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool any = false;
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote) {
            if (c == quote) quote = 0;
            else if (quote == '"' && c == '\\' && i + 1 < line.size() && (line[i + 1] == '"' || line[i + 1] == '\\')) cur += line[++i];
            else cur += c;
        } else if (c == '\'' || c == '"') quote = c, any = true;
        else if (std::isspace(static_cast<unsigned char>(c))) {
            if (any || !cur.empty()) out.push_back(cur), cur.clear(), any = false;
        } else cur += c;
    }
    if (any || !cur.empty()) out.push_back(cur);
    return out;
}

std::string joinArgs(const std::vector<std::string>& args) {
    std::string out;
    for (const std::string& a : args) {
        const bool plain = !a.empty() && a.find_first_of(" \t\"'\\") == std::string::npos;
        if (!out.empty()) out += ' ';
        if (plain) out += a;
        else {
            out += '"';
            for (char c : a) out += (c == '"' || c == '\\' ? "\\" : "") + std::string(1, c);
            out += '"';
        }
    }
    return out;
}

std::string buildSpawn(const Settings& s, const Turn& t, Spawn& out) {
    out = {};
    const Harness* h = findHarness(s.backend);
    if (!h) return "unknown backend '" + s.backend + "'";
    if (s.command.empty()) return "no agent command is set (Agent panel > Settings)";
    out.cwd = t.cwd;
    harness::baseEnv(s, t, out);
    out.argv.push_back(s.command);
    return h->build(s, t, out);
}

void parseLine(const std::string& backend, const std::string& line, std::vector<Event>& out) {
    if (line.empty()) return;
    if (const Harness* h = findHarness(backend)) h->parse(line, out);
}

// ------------------------------------------------------------------------------------------------------ the process

SessionManager::~SessionManager() {
    stopRequested_ = true;
    if (pid_ > 0 && running_) ::kill(-pid_, SIGKILL);
    join();
}

void SessionManager::join() {
    if (reader_.joinable()) reader_.join();
    if (writer_.joinable()) writer_.join();
}

bool SessionManager::busy() const {
    if (running_) return true;
    std::lock_guard lock(m_);
    return !queue_.empty();
}

void SessionManager::poll(std::vector<Event>& out) {
    std::lock_guard lock(m_);
    for (auto& e : queue_) out.push_back(std::move(e));
    queue_.clear();
}

void SessionManager::stop() {
    if (!running_) return;
    stopRequested_ = true;
    if (pid_ > 0) ::kill(-pid_, SIGTERM);
}

std::string SessionManager::start(const Settings& s, const Turn& t) {
    if (running_) return "the agent is still working on the last message";
    join();
    Spawn sp;
    if (auto why = buildSpawn(s, t, sp); !why.empty()) return why;
    int in[2], out[2], err[2];
    if (::pipe2(in, O_CLOEXEC) || ::pipe2(out, O_CLOEXEC) || ::pipe2(err, O_CLOEXEC)) return std::string("pipe: ") + std::strerror(errno);
    std::vector<char*> argv, envp;
    std::vector<std::string> envStrings;
    for (auto& a : sp.argv) argv.push_back(a.data());
    argv.push_back(nullptr);
    for (auto& [k, v] : sp.env) envStrings.push_back(k + "=" + v);
    for (auto& e : envStrings) envp.push_back(e.data());
    envp.push_back(nullptr);
    const std::string cwd = sp.cwd.string();
    const pid_t parent = ::getpid();
    const pid_t pid = ::fork();
    if (pid < 0) return std::string("fork: ") + std::strerror(errno);
    if (pid == 0) { // only async-signal-safe calls from here
        ::setpgid(0, 0);
        ::prctl(PR_SET_PDEATHSIG, SIGKILL); // the editor dies, the agent dies (the forking thread is the main thread)
        if (::getppid() != parent) ::_exit(127);
        ::dup2(in[0], 0), ::dup2(out[1], 1), ::dup2(err[1], 2);
        if (!cwd.empty() && ::chdir(cwd.c_str()) != 0) ::_exit(126);
        ::execvpe(argv[0], argv.data(), envp.data());
        const char msg[] = "ou-editor: cannot start the agent command\n";
        if (::write(2, msg, sizeof msg - 1) < 0) {}
        ::_exit(127);
    }
    ::setpgid(pid, pid); // also from the parent: no race with the child's own call
    ::close(in[0]), ::close(out[1]), ::close(err[1]);
    pid_ = pid, out_ = out[0], err_ = err[0];
    stopRequested_ = false, running_ = true;
    {
        std::lock_guard lock(m_);
        queue_.clear();
    }
    writer_ = std::thread([fd = in[1], data = std::move(sp.stdinData)] {
        size_t off = 0;
        while (off < data.size()) {
            const ssize_t n = ::write(fd, data.data() + off, data.size() - off);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break; // the child closed its stdin (or died)
            off += size_t(n);
        }
        ::close(fd);
    });
    reader_ = std::thread([this, b = s.backend] { run(b); });
    return "";
}

void SessionManager::run(std::string backend) {
    // Debug aid: OU_AGENT_TRANSCRIPT=<file> keeps the CLI's raw stdout lines (the parser tests' recordings come from it).
    const char* trPath = std::getenv("OU_AGENT_TRANSCRIPT");
    FILE* tr = trPath ? std::fopen(trPath, "a") : nullptr;
    ::signal(SIGPIPE, SIG_IGN);
    std::string buf[2];
    int fds[2] = {out_, err_};
    bool open[2] = {true, true};
    const auto push = [&](std::vector<Event>& evs) {
        if (evs.empty()) return;
        std::lock_guard lock(m_);
        for (auto& e : evs) queue_.push_back(std::move(e));
        evs.clear();
    };
    auto killedAt = std::chrono::steady_clock::time_point{};
    bool termSent = false;
    std::vector<Event> evs;
    int status = 0;
    bool reaped = false;
    while (!reaped) {
        pollfd p[2];
        int n = 0, idx[2];
        for (int i = 0; i < 2; ++i)
            if (open[i]) p[n] = {fds[i], POLLIN, 0}, idx[n++] = i;
        if (n) ::poll(p, nfds_t(n), 100);
        else std::this_thread::sleep_for(std::chrono::milliseconds(50));
        for (int k = 0; k < n; ++k) {
            if (!(p[k].revents & (POLLIN | POLLHUP | POLLERR))) continue;
            char chunk[65536];
            const ssize_t r = ::read(fds[idx[k]], chunk, sizeof chunk);
            if (r <= 0) {
                if (r < 0 && (errno == EINTR || errno == EAGAIN)) continue;
                open[idx[k]] = false;
                continue;
            }
            buf[idx[k]].append(chunk, size_t(r));
            size_t nl;
            while ((nl = buf[idx[k]].find('\n')) != std::string::npos) {
                std::string line = buf[idx[k]].substr(0, nl);
                buf[idx[k]].erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (idx[k] == 0 && tr) std::fprintf(tr, "%s\n", line.c_str());
                if (idx[k] == 0) parseLine(backend, line, evs);
                else if (!line.empty()) {
                    Event e;
                    e.kind = Event::Kind::Stderr, e.text = line;
                    evs.push_back(std::move(e));
                }
            }
            push(evs);
        }
        if (stopRequested_) { // SIGTERM was sent by stop(); the group dies hard when it ignores that
            if (!termSent) termSent = true, killedAt = std::chrono::steady_clock::now();
            else if (std::chrono::steady_clock::now() - killedAt > std::chrono::milliseconds(1500)) ::kill(-pid_, SIGKILL);
        }
        if (!open[0] && !open[1]) {
            const pid_t w = ::waitpid(pid_t(pid_), &status, WNOHANG);
            if (w == pid_) reaped = true;
            else if (w < 0) reaped = true;
            else std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    for (int i = 0; i < 2; ++i) { // an unterminated last line
        if (!buf[i].empty()) {
            if (i == 0) parseLine(backend, buf[i], evs);
            else {
                Event e;
                e.kind = Event::Kind::Stderr, e.text = buf[i];
                evs.push_back(std::move(e));
            }
        }
        ::close(fds[i]);
    }
    Event e;
    e.kind = Event::Kind::Exited, e.code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0), e.stopped = stopRequested_;
    evs.push_back(std::move(e));
    push(evs);
    ::kill(-pid_, SIGKILL); // stragglers of the group (a shell's children)
    if (tr) std::fclose(tr);
    running_ = false;
}

} // namespace ou::agent
