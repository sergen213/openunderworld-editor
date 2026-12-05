#include "agent/Harness.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>

#include "agent/Image.hpp"

namespace ou::agent {

const std::vector<const Harness*>& harnesses() {
    static const std::vector<const Harness*> all = {&kClaudeHarness, &kOmpHarness, &kPiHarness, &kCodexHarness, &kGenericHarness, &kMockHarness};
    return all;
}

const Harness* findHarness(const std::string& id) {
    for (const Harness* h : harnesses())
        if (id == h->id) return h;
    return nullptr;
}

namespace {

// First executable called `command` (a path with a slash is taken as it is).
std::string findExecutable(const std::string& command) {
    namespace fs = std::filesystem;
    std::error_code ec;
    auto ok = [&](const fs::path& p) { return fs::is_regular_file(p, ec) && ::access(p.c_str(), X_OK) == 0; };
    if (command.find('/') != std::string::npos) return ok(command) ? command : std::string();
    const char* path = std::getenv("PATH");
    std::string dirs = path ? path : "";
    for (size_t b = 0; b <= dirs.size();) {
        size_t e = dirs.find(':', b);
        if (e == std::string::npos) e = dirs.size();
        const fs::path p = fs::path(dirs.substr(b, e - b)) / command;
        if (!dirs.substr(b, e - b).empty() && ok(p)) return p.string();
        b = e + 1;
    }
    return {};
}

// Runs argv with the harness' environment; true + output when it ended within `seconds`.
bool runProbe(const std::vector<std::string>& argvIn, const std::map<std::string, std::string>& env, int seconds, int& status, std::string& output) {
    int out[2];
    if (::pipe2(out, O_CLOEXEC)) return false;
    std::vector<char*> argv, envp;
    std::vector<std::string> argvS = argvIn, envS;
    for (auto& a : argvS) argv.push_back(a.data());
    argv.push_back(nullptr);
    for (auto& [k, v] : env) envS.push_back(k + "=" + v);
    for (auto& e : envS) envp.push_back(e.data());
    envp.push_back(nullptr);
    const pid_t pid = ::fork();
    if (pid < 0) return false;
    if (pid == 0) {
        ::setpgid(0, 0);
        const int nul = ::open("/dev/null", O_RDWR);
        ::dup2(nul, 0), ::dup2(out[1], 1), ::dup2(nul, 2);
        ::execvpe(argv[0], argv.data(), envp.data());
        ::_exit(127);
    }
    ::close(out[1]);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    bool done = false;
    while (!done && std::chrono::steady_clock::now() < end) {
        pollfd p{out[0], POLLIN, 0};
        if (::poll(&p, 1, 100) > 0) {
            char buf[1024];
            const ssize_t n = ::read(out[0], buf, sizeof buf);
            if (n > 0 && output.size() < 8192) output.append(buf, size_t(n));
        }
        int st = 0;
        if (::waitpid(pid, &st, WNOHANG) == pid) done = true, status = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
    }
    if (!done) ::kill(-pid, SIGKILL), ::waitpid(pid, nullptr, 0);
    ::close(out[0]);
    return done;
}

} // namespace

HarnessStatus detectHarness(const Harness& h, const std::string& command) {
    HarnessStatus st;
    const std::string cmd = command.empty() ? h.command : command;
    st.path = cmd.empty() ? std::string() : findExecutable(cmd);
    if (st.path.empty()) return st.state = HarnessStatus::State::NotFound, st.detail = cmd.empty() ? "no command set" : "'" + cmd + "' not found on PATH", st;
    st.state = HarnessStatus::State::Unknown, st.detail = "found; it uses its own login";
    if (!*h.loginProbe) return st;
    std::vector<std::string> argv = {st.path};
    for (const std::string& a : splitArgs(h.loginProbe)) argv.push_back(a);
    Spawn sp;
    harness::baseEnv({}, {}, sp);
    int status = 0;
    std::string output;
    if (!runProbe(argv, sp.env, 5, status, output)) return st.detail = "found; login check timed out", st;
    const bool claudeStyle = output.find("\"loggedIn\"") != std::string::npos; // claude auth status prints JSON, exit 0 either way
    const bool in = claudeStyle ? output.find("\"loggedIn\": true") != std::string::npos || output.find("\"loggedIn\":true") != std::string::npos : status == 0;
    st.state = in ? HarnessStatus::State::LoggedIn : HarnessStatus::State::NotLoggedIn;
    st.detail = in ? "found, logged in" : "found, but not logged in (log in with the CLI itself; an API key in the environment needs its NAME in 'Pass-through env names')";
    return st;
}

namespace harness {

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    for (size_t p = 0; (p = s.find(from, p)) != std::string::npos; p += to.size()) s.replace(p, from.size(), to);
    return s;
}

namespace {
// Always handed on: where the CLI finds its own login and its network settings. Nothing else of the editor's
// environment reaches it (API keys in the environment stay behind unless the user lists their names).
const char* const kBaseEnv[] = {"PATH", "HOME", "USER", "LOGNAME", "LANG", "LC_ALL", "LC_CTYPE", "SHELL", "TMPDIR", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME",
                                "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME", "SSL_CERT_FILE", "SSL_CERT_DIR", "NODE_EXTRA_CA_CERTS", "HTTP_PROXY",
                                "HTTPS_PROXY", "NO_PROXY", "http_proxy", "https_proxy", "no_proxy", "ALL_PROXY", "all_proxy", "TERM"};
bool validEnvName(const std::string& n) {
    return !n.empty() && std::all_of(n.begin(), n.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; });
}
} // namespace

void baseEnv(const Settings& s, const Turn& t, Spawn& out) {
    auto& env = out.env;
    for (const char* n : kBaseEnv)
        if (const char* v = std::getenv(n)) env[n] = v;
    for (const std::string& n : s.passEnv)
        if (validEnvName(n))
            if (const char* v = std::getenv(n.c_str())) env[n] = v;
    env["OU_AGENT_SOCKET"] = t.socket, env["OU_AGENT_TOKEN"] = t.token, env["OU_AGENT_MCP_CONFIG"] = t.mcpConfig.string();
    env["OU_AGENT_BRIEFING"] = t.briefing.string();
}

std::string toolName(const std::string& name) {
    for (const char* p : {"mcp__ou-editor__", "mcp__ou_editor__", "mcp__ou_editor_"})
        if (name.rfind(p, 0) == 0) return name.substr(std::string(p).size());
    return name;
}

std::filesystem::path scratch(const Turn& t) {
    std::filesystem::path d = t.mcpConfig.string() + ".d";
    std::error_code ec;
    std::filesystem::create_directories(d, ec);
    ::chmod(d.c_str(), 0700);
    return d;
}

std::vector<std::filesystem::path> writeImages(const Turn& t) {
    std::vector<std::filesystem::path> out;
    int n = 0;
    for (const ChatImage& i : t.images) {
        const std::string ext = i.mime == "image/jpeg" ? ".jpg" : ".png";
        const auto p = scratch(t) / ("attach-" + std::to_string(++n) + ext);
        std::ofstream(p, std::ios::binary | std::ios::trunc) << unbase64(i.base64);
        out.push_back(p);
    }
    return out;
}

void resultContent(const nlohmann::json& c, Event& e) {
    if (c.is_string()) e.text = c.get<std::string>();
    else if (c.is_array())
        for (const auto& p : c) {
            const std::string type = p.value("type", "");
            if (type == "text") e.text += (e.text.empty() ? "" : "\n") + p.value("text", "");
            else if (type == "image") {
                if (p.contains("source") && p["source"].value("data", nlohmann::json()).is_string())
                    e.images.push_back({p["source"].value("media_type", "image/png"), p["source"]["data"].get<std::string>()});
                else if (p.value("data", nlohmann::json()).is_string())
                    e.images.push_back({p.value("mimeType", p.value("mime_type", "image/png")), p["data"].get<std::string>()});
            }
        }
}

Event event(Event::Kind k, std::string text) {
    Event e;
    e.kind = k, e.text = std::move(text);
    return e;
}

} // namespace harness
} // namespace ou::agent
