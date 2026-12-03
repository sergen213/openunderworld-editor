#include "editor/EditorTest.hpp"

#include <cstdio>
#include <fstream>
#include <set>
#include <stdexcept>

namespace ou::editor {
namespace {

const std::set<std::string> kCommands{"open-level", "wait-frames", "set-camera", "select-uid", "toggle-panel", "play",
                                      "simulate",   "pause",       "step",       "stop",       "mark",         "screenshot", "mouse",
                                      "command",    "key",         "new-project", "open-project", "close-project", "save-project",
                                      "reload",     "select-key",  "set-transform", "set-property", "set-meta",  "create",
                                      "duplicate",  "delete",      "undo",       "redo",
                                      "tool",       "click",       "box",        "gizmo",      "surface",   "bookmark",
                                      "set-view",   "frame-all",   "drop-to-surface", "focus", "clear-selection",
                                      "content-wait", "content-browse", "content-select", "content-thumbnail", "content-place",
                                      "content-open", "content-favourite", "content-rename", "content-delete", "content-write",
                                      "content-refresh", "content-inspect", "content-view", "content-import", "content-reimport", "content-place-model", "content-set-mesh",
    "content-export",
                                      "restart",    "time-scale", "runtime-select", "trace", "focus-panel", "console", "validate", "log-line", "open-log", "validation-select",
                                      "graphics",   "revert-graphics", "brightness", "view-mode", "time-of-day", "show-overlays",
                                      "select-light", "light-preview", "set-light", "set-environment", "environment-preview", "light-shapes",
                                      "select-water", "set-water", "water-shapes", "water-debug", "select-material", "validate-shader",
                                      "graph-add-node", "graph-link", "graph-set-param", "graph-move-node", "graph-remove-node", "graph-tab", "anim-subject", "anim-clip", "anim-time", "anim-play", "anim-set", "anim-mark", "audio-source", "audio-play", "audio-stop", "audio-select-marker", "audio-marker-set", "audio-marker-reset", "fx-select", "fx-preview", "fx-tweak",
                                      "place-lara",
                                      "physics-overlays", "physics-query", "select-body", "terrain-group",
                                      "palette-wait", "palette-place", "palette-arm", "set-trigger", "trigger-handle", // LevelTools.cpp
                                      "copy", "paste", "clipboard-text", "replace", "arrange", "layer", "tag", "selection-set",
                                      "outliner-filter", "section-open", // Organize.cpp
                                      "measure", "bounds", "level-preview", "level-select", "level-variant", "level-export",
                                      "level-import", "level-notes"}; // Levels.cpp
const std::set<std::string> kOps{"eq", "ne", "min", "max"};

[[noreturn]] void bad(size_t i, const std::string& why) { throw std::runtime_error("step " + std::to_string(i + 1) + ": " + why); }

void requireVec3(const nlohmann::json& s, const char* key, size_t i) {
    if (!s.contains(key) || !s[key].is_array() || s[key].size() != 3) bad(i, std::string(key) + " must be [x, y, z]");
    for (const auto& v : s[key])
        if (!v.is_number()) bad(i, std::string(key) + " must be numbers");
}

} // namespace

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
                else if (k != "expect") bad(i, "unknown key " + k);
            if (ops != 1) bad(i, "an expectation has exactly one of eq / ne / min / max");
            if ((s.contains("min") && !s["min"].is_number()) || (s.contains("max") && !s["max"].is_number())) bad(i, "min / max take numbers");
        } else {
            const std::string d = s.value("do", "");
            if (!kCommands.contains(d)) bad(i, "unknown command \"" + d + "\"");
            if (d == "open-level" && !s.value("unit", std::string()).size()) bad(i, "open-level needs \"unit\"");
            if (d == "open-level" && s.contains("spawn") && (!s["spawn"].is_array() || s["spawn"].size() != 4)) bad(i, "spawn is [x, y, z, yawDeg]");
            if (d == "wait-frames" && !(s.contains("frames") && s["frames"].is_number_integer() && s["frames"].get<int>() >= 0))
                bad(i, "wait-frames needs \"frames\" >= 0");
            if (d == "set-camera") requireVec3(s, "position", i), requireVec3(s, "target", i);
            if (d == "select-uid" && !(s.contains("uid") && s["uid"].is_number_integer())) bad(i, "select-uid needs \"uid\"");
            if (d == "toggle-panel" && !s.value("panel", std::string()).size()) bad(i, "toggle-panel needs \"panel\"");
            if (d == "screenshot" && !s.value("path", std::string()).size()) bad(i, "screenshot needs \"path\"");
            if (d == "command" && !s.value("id", std::string()).size()) bad(i, "command needs \"id\"");
            if ((d == "new-project" || d == "open-project") && !s.value("path", std::string()).size()) bad(i, d + " needs \"path\"");
            if (d == "select-key" && !s.value("key", std::string()).size()) bad(i, "select-key needs \"key\" (unit/kind:id)");
            if (d == "set-transform") {
                if (!s.contains("position") && !s.contains("offset") && !s.contains("rotation") && !s.contains("scale"))
                    bad(i, "set-transform needs position / offset / rotation / scale");
                for (const char* k : {"position", "offset", "rotation", "scale"})
                    if (s.contains(k)) requireVec3(s, k, i);
            }
            if ((d == "set-property" || d == "set-meta") && (!s.value("field", std::string()).size() || !s.contains("value")))
                bad(i, d + " needs \"field\" and \"value\"");
            if (d == "create" && !(s.contains("objectId") && s["objectId"].is_number_integer())) bad(i, "create needs \"objectId\"");
            if (d == "create") requireVec3(s, "position", i);
            const auto frac = [&](const char* k) {
                if (!(s.contains(k) && s[k].is_array() && s[k].size() == 2 && s[k][0].is_number() && s[k][1].is_number()))
                    bad(i, d + " needs \"" + k + "\": [fx, fy]");
            };
            if (d == "click" && !s.contains("key")) frac("at");
            if (d == "box") frac("from"), frac("to");
            if (d == "surface") frac("at");
            if (d == "gizmo") {
                if (!s.contains("translate") && !s.contains("rotate") && !s.contains("scale")) bad(i, "gizmo needs translate / rotate / scale");
                for (const char* k : {"translate", "rotate", "scale"})
                    if (s.contains(k)) requireVec3(s, k, i);
            }
            if (d == "bookmark" && !s.contains("store") && !s.contains("recall")) bad(i, "bookmark needs \"store\" or \"recall\": 1..9");
            if (d == "key" && !s.value("key", std::string()).size()) bad(i, "key needs \"key\" (e.g. \"Ctrl+Shift+P\")");
            if ((d == "console" || d == "log-line") && !s.value(d == "console" ? "line" : "text", std::string()).size()) bad(i, d + " needs text");
            if (d == "runtime-select" && !(s.contains("uid") && s["uid"].is_number_integer())) bad(i, "runtime-select needs \"uid\"");
            if (d == "time-scale" && !(s.contains("scale") && s["scale"].is_number())) bad(i, "time-scale needs \"scale\" (0.1 .. 4)");
            if ((d == "play" || d == "simulate") && s.contains("from") &&
                !(s["from"] == "start" || s["from"] == "selection" || s["from"] == "camera"))
                bad(i, "\"from\" is start | selection | camera");
            if (d == "graphics" && !(s.contains("set") && s["set"].is_object()) && !(s.contains("renderer") && s["renderer"].is_string()))
                bad(i, "graphics needs \"set\": {flag: value} and / or \"renderer\"");
            if (d == "brightness" && !(s.contains("value") && s["value"].is_number())) bad(i, "brightness needs \"value\"");
            if (d == "view-mode" && !(s.contains("mode") && s["mode"].is_string())) bad(i, "view-mode needs \"mode\" (lit, wireframe, ...)");
            if (d == "time-of-day" && !(s.contains("hours") && s["hours"].is_number())) bad(i, "time-of-day needs \"hours\"");
            if ((d == "set-light" || (d == "set-environment" && !s.value("reset", false)) || (d == "environment-preview" && !s.value("clear", false))) &&
                !(s.contains("field") && s["field"].is_string() && s.contains("value")))
                bad(i, d + " needs \"field\" and \"value\"");
            if (d == "set-water" && !s.value("reset", false) && !s.contains("surface") && !(s.contains("field") && s["field"].is_string() && s.contains("value")))
                bad(i, "set-water needs \"field\" and \"value\" (or \"reset\": true)");
            if (d == "water-shapes" && !(s.contains("mode") && s["mode"].is_string())) bad(i, "water-shapes needs \"mode\": off | selected | all");
            if (d == "water-debug" && !(s.contains("view") && s["view"].is_number_integer())) bad(i, "water-debug needs \"view\": 0..6");
            if (d == "light-shapes" && !(s.contains("mode") && s["mode"].is_string())) bad(i, "light-shapes needs \"mode\": off | selected | all");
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
    // Expectations run back to back in one frame; a command ends the frame.
    while (next_ < steps_.size()) {
        const auto& s = steps_[next_++];
        const std::string where = "step " + std::to_string(next_);
        if (s.contains("expect")) {
            const std::string probe = s["expect"];
            const auto v = host.probe(probe);
            const std::string why = !v ? "unknown probe" : checkExpectation(s, *v);
            std::printf("editor-test: %s expect %s: %s\n", where.c_str(), probe.c_str(), why.empty() ? ("ok (" + v->dump() + ")").c_str() : why.c_str());
            if (!why.empty()) failures_.push_back(where + " " + probe + ": " + why);
            continue;
        }
        const std::string d = s["do"];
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
