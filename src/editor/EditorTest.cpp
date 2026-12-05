#include "editor/EditorTest.hpp"
#include "editor/TestModule.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <set>
#include <stdexcept>

namespace ou::editor {
namespace {

// The core steps (EditorApp::run); the rest come from the test modules (TestModule.hpp).
const std::set<std::string> kCommands{"open-level", "wait-frames", "set-camera", "select-uid", "toggle-panel", "play",
                                      "simulate",   "pause",       "step",       "stop",       "mark",         "screenshot",
                                      "mouse",      "command",     "key",        "wait-until"};
const std::set<std::string> kOps{"eq", "ne", "min", "max"};

[[noreturn]] void bad(size_t i, const std::string& why) { throw std::runtime_error("step " + std::to_string(i + 1) + ": " + why); }

void requireVec3(const nlohmann::json& s, const char* key, size_t i) {
    if (auto why = vec3Problem(s, key); !why.empty()) bad(i, why);
}

std::vector<TestModule>& registry() {
    static std::vector<TestModule> modules;
    return modules;
}

} // namespace

TestModuleRegistration::TestModuleRegistration(TestModule m) {
    auto& r = registry();
    const auto at = std::ranges::lower_bound(r, m.order, {}, &TestModule::order);
    if (at != r.end() && at->order == m.order) { // dispatch order between the two would be arbitrary
        std::fprintf(stderr, "ou-editor: test modules %s and %s share order %d\n", at->name.c_str(), m.name.c_str(), m.order);
        std::abort();
    }
    r.insert(at, std::move(m));
}

const std::vector<TestModule>& testModules() { return registry(); }

std::string vec3Problem(const nlohmann::json& s, const char* key) {
    if (!s.contains(key) || !s[key].is_array() || s[key].size() != 3) return std::string(key) + " must be [x, y, z]";
    for (const auto& v : s[key])
        if (!v.is_number()) return std::string(key) + " must be numbers";
    return "";
}

EditorTest EditorTest::load(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    try {
        return parse(nlohmann::json::parse(in));
    } catch (const nlohmann::json::exception& e) {
        throw std::runtime_error(file.string() + ": " + e.what());
    }
}

EditorTest EditorTest::parse(const nlohmann::json& j) {
    if (!j.is_object() || j.value("version", 0) != 1) throw std::runtime_error("not an editor test (\"version\": 1 missing)");
    for (const auto& [k, v] : j.items())
        if (k != "version" && k != "name" && k != "steps" && k != "maxFrames") throw std::runtime_error("unknown key " + k);
    if (!j.contains("steps") || !j["steps"].is_array() || j["steps"].empty()) throw std::runtime_error("\"steps\" must be a non-empty array");
    EditorTest t;
    t.name_ = j.value("name", std::string("editor test"));
    t.maxFrames_ = j.value("maxFrames", 3600);
    for (size_t i = 0; i < j["steps"].size(); ++i) {
        const auto& s = j["steps"][i];
        if (!s.is_object()) bad(i, "not an object");
        if (s.contains("expect")) {
            if (!s["expect"].is_string()) bad(i, "\"expect\" names a probe");
            int ops = 0;
            for (const auto& [k, v] : s.items())
                if (kOps.contains(k)) ++ops;
                else if (k == "if") { // the expectation holds only where that probe reads true (rt.supported, ...)
                    if (!v.is_string()) bad(i, "\"if\" names a probe");
                } else if (k != "expect") bad(i, "unknown key " + k);
            if (ops != 1) bad(i, "an expectation has exactly one of eq / ne / min / max");
            if ((s.contains("min") && !s["min"].is_number()) || (s.contains("max") && !s["max"].is_number())) bad(i, "min / max take numbers");
        } else {
            const std::string d = s.value("do", "");
            const TestModule* module = nullptr;
            for (const auto& m : testModules())
                if (std::ranges::find(m.steps, d) != m.steps.end()) module = &m;
            if (!module && !kCommands.contains(d)) bad(i, "unknown command \"" + d + "\"");
            if (d == "open-level" && !s.value("unit", std::string()).size()) bad(i, "open-level needs \"unit\"");
            if (d == "open-level" && s.contains("spawn") && (!s["spawn"].is_array() || s["spawn"].size() != 4)) bad(i, "spawn is [x, y, z, yawDeg]");
            if (d == "wait-frames" && !(s.contains("frames") && s["frames"].is_number_integer() && s["frames"].get<int>() >= 0))
                bad(i, "wait-frames needs \"frames\" >= 0");
            if (d == "wait-until" && !(s.value("probe", std::string()).size() && (s.contains("eq") || s.contains("ne") || s.contains("min") || s.contains("max"))))
                bad(i, "wait-until needs \"probe\" and eq / ne / min / max");
            if (d == "set-camera") requireVec3(s, "position", i), requireVec3(s, "target", i);
            if (d == "select-uid" && !(s.contains("uid") && s["uid"].is_number_integer())) bad(i, "select-uid needs \"uid\"");
            if (d == "toggle-panel" && !s.value("panel", std::string()).size()) bad(i, "toggle-panel needs \"panel\"");
            if (d == "screenshot" && !s.value("path", std::string()).size()) bad(i, "screenshot needs \"path\"");
            if (d == "command" && !s.value("id", std::string()).size()) bad(i, "command needs \"id\"");
            if (d == "key" && !s.value("key", std::string()).size()) bad(i, "key needs \"key\" (e.g. \"Ctrl+Shift+P\")");
            if ((d == "play" || d == "simulate") && s.contains("from") &&
                !(s["from"] == "start" || s["from"] == "selection" || s["from"] == "camera"))
                bad(i, "\"from\" is start | selection | camera");
            if (module && module->check)
                if (auto why = module->check(d, s); !why.empty()) bad(i, why);
        }
        t.steps_.push_back(s);
    }
    return t;
}

std::string checkExpectation(const nlohmann::json& e, const nlohmann::json& v) {
    if (e.contains("eq")) return v == e["eq"] ? "" : "expected " + e["eq"].dump() + ", got " + v.dump();
    if (e.contains("ne")) return v != e["ne"] ? "" : "expected not " + e["ne"].dump();
    if (!v.is_number()) return "expected a number, got " + v.dump();
    if (e.contains("min")) return v.get<double>() >= e["min"].get<double>() ? "" : "expected >= " + e["min"].dump() + ", got " + v.dump();
    return v.get<double>() <= e["max"].get<double>() ? "" : "expected <= " + e["max"].dump() + ", got " + v.dump();
}

bool EditorTest::frame(Host& host) {
    if (done_) return true;
    if (++frames_ > maxFrames_) {
        failures_.push_back("timed out after " + std::to_string(maxFrames_) + " frames at step " + std::to_string(next_ + 1));
        return done_ = true;
    }
    if (waiting_ > 0) {
        --waiting_;
        return false;
    }
    if (until_) { // wait-until: the probe must meet its expectation within the step's frames, else the run fails
        const auto& u = *until_;
        const auto v = host.probe(u["probe"].get<std::string>());
        if (v && checkExpectation(u, *v).empty()) {
            std::printf("editor-test: step %zu wait-until %s: ok (%s)\n", next_, u["probe"].get<std::string>().c_str(), v->dump().c_str());
            until_ = nullptr;
        } else if (--untilLeft_ <= 0) {
            failures_.push_back("step " + std::to_string(next_) + " wait-until " + u["probe"].get<std::string>() + ": " + (v ? checkExpectation(u, *v) : "unknown probe"));
            until_ = nullptr;
        } else
            return false;
    }
    // Expectations run back to back in one frame; a command ends the frame.
    while (next_ < steps_.size()) {
        const auto& s = steps_[next_++];
        const std::string where = "step " + std::to_string(next_);
        if (s.contains("expect")) {
            const std::string probe = s["expect"];
            if (s.contains("if")) {
                const auto cond = host.probe(s["if"].get<std::string>());
                if (!cond) {
                    failures_.push_back(where + " if " + s["if"].get<std::string>() + ": unknown probe");
                    continue;
                }
                if (*cond != true) {
                    std::printf("editor-test: %s expect %s: skipped (%s is %s)\n", where.c_str(), probe.c_str(),
                                s["if"].get<std::string>().c_str(), cond->dump().c_str());
                    continue;
                }
            }
            const auto v = host.probe(probe);
            const std::string why = !v ? "unknown probe" : checkExpectation(s, *v);
            std::printf("editor-test: %s expect %s: %s\n", where.c_str(), probe.c_str(), why.empty() ? ("ok (" + v->dump() + ")").c_str() : why.c_str());
            if (!why.empty()) failures_.push_back(where + " " + probe + ": " + why);
            continue;
        }
        const std::string d = s["do"];
        if (d == "wait-until") {
            until_ = &s, untilLeft_ = s.value("frames", 600);
            return false;
        }
        if (d == "wait-frames") {
            waiting_ = s["frames"].get<int>();
            return false;
        }
        const std::string error = host.run(s);
        std::printf("editor-test: %s %s%s%s\n", where.c_str(), d.c_str(), error.empty() ? "" : ": ", error.c_str());
        if (const bool fails = s.value("fails", false); error.empty() == fails) // "fails": true = the step must be refused
            failures_.push_back(where + " " + d + (fails ? ": done, but it should have been refused" : ": " + error));
        return false;
    }
    return done_ = true;
}

} // namespace ou::editor
