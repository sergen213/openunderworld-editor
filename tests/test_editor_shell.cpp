// The editor shell's logic without a window: camera controls, the editor test runner, log capture lines.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <set>

#include "editor/EditorCamera.hpp"
#include "editor/EditorTest.hpp"
#include "editor/LogCapture.hpp"
#include "editor/Panel.hpp"
#include "editor/TestModule.hpp"

using namespace ou::editor;

namespace {
float dist(glm::vec3 a, glm::vec3 b) { return glm::distance(a, b); }
} // namespace

TEST(EditorCamera, OrbitKeepsThePivot) {
    EditorCamera c;
    c.lookAt({0, -1000, 500}, {100, 200, 0});
    const glm::vec3 pivot = c.pivot();
    EXPECT_NEAR(dist(pivot, {100, 200, 0}), 0, 0.5f);
    c.orbit({240, -80});
    EXPECT_NEAR(dist(c.pivot(), pivot), 0, 0.5f);
    EXPECT_NEAR(dist(c.position, pivot), c.orbitDistance, 0.5f);
}

TEST(EditorCamera, PitchStopsShortOfStraightUp) {
    EditorCamera c;
    c.look({0, -100000});
    EXPECT_LT(c.pitch, 1.5708f);
    EXPECT_GT(c.forward().z, 0.99f);
    EXPECT_FALSE(std::isnan(c.right().x));
}

TEST(EditorCamera, DollyNeverPassesThePivot) {
    EditorCamera c;
    c.lookAt({0, 0, 0}, {1000, 0, 0});
    for (int i = 0; i < 100; ++i) c.dolly(5);
    EXPECT_LT(c.position.x, 1000);
    EXPECT_GE(c.orbitDistance, 10);
    c.dolly(-4);
    EXPECT_LT(c.position.x, 990);
}

TEST(EditorCamera, FlyMovesAlongTheView) {
    EditorCamera c;
    c.yaw = 0, c.pitch = 0, c.speed = 1000;
    c.fly({0, 1, 0}, 0.5f);
    EXPECT_NEAR(c.position.x, 500, 1e-3);
    c.fly({1, 0, 0}, 0.5f); // right of +X is -Y
    EXPECT_NEAR(c.position.y, -500, 1e-3);
}

namespace {
struct FakeHost : EditorTest::Host {
    int ticks = 0;
    std::vector<std::string> ran;
    std::optional<nlohmann::json> probe(const std::string& name) override {
        if (name == "ticks") return ticks;
        if (name == "yes" || name == "no") return name == "yes";
        return std::nullopt;
    }
    std::string run(const nlohmann::json& step) override {
        ran.push_back(step["do"]);
        return step["do"] == "stop" ? "not playing" : "";
    }
};
EditorTest scenario(const char* json) { return EditorTest::parse(nlohmann::json::parse(json)); }
} // namespace

TEST(EditorTest, RejectsMalformedScenarios) {
    EXPECT_THROW(scenario(R"({"steps": [{"do": "play"}]})"), std::runtime_error);              // no version
    EXPECT_THROW(scenario(R"({"version": 1, "steps": [{"do": "fly"}]})"), std::runtime_error); // unknown command
    EXPECT_THROW(scenario(R"({"version": 1, "steps": [{"expect": "ticks", "eq": 1, "min": 0}]})"), std::runtime_error);
    EXPECT_THROW(scenario(R"({"version": 1, "steps": [{"do": "set-camera", "position": [1, 2]}]})"), std::runtime_error);
    EXPECT_THROW(scenario(R"({"version": 1, "bogus": 0, "steps": [{"do": "play"}]})"), std::runtime_error);
}

TEST(EditorTest, RunsStepsFrameByFrameAndReportsFailures) {
    auto t = scenario(R"({"version": 1, "steps": [
        {"do": "play"}, {"do": "wait-frames", "frames": 2}, {"expect": "ticks", "min": 3},
        {"expect": "nope", "eq": 0}, {"do": "stop"}]})");
    FakeHost h;
    int frames = 0;
    while (!t.frame(h)) ++h.ticks, ++frames;
    EXPECT_EQ(h.ran, (std::vector<std::string>{"play", "stop"}));
    EXPECT_FALSE(t.passed());
    ASSERT_EQ(t.failures().size(), 2u); // unknown probe, failed command (ticks reached 3 after the wait)
    EXPECT_NE(t.failures()[0].find("unknown probe"), std::string::npos);
    EXPECT_NE(t.failures()[1].find("not playing"), std::string::npos);
}

TEST(EditorTest, TimesOut) {
    auto t = scenario(R"({"version": 1, "maxFrames": 5, "steps": [{"do": "wait-frames", "frames": 100}]})");
    FakeHost h;
    while (!t.frame(h)) {}
    EXPECT_FALSE(t.passed());
}

TEST(EditorTest, Expectations) {
    EXPECT_EQ(checkExpectation({{"eq", "edit"}}, "edit"), "");
    EXPECT_NE(checkExpectation({{"ne", 3}}, 3), "");
    EXPECT_EQ(checkExpectation({{"min", 2}}, 2.5), "");
    EXPECT_NE(checkExpectation({{"max", 2}}, "x"), "");
}

// "if": the expectation is checked only where that probe reads true; an unknown condition probe is a failure.
TEST(EditorTest, ConditionalExpectations) {
    EXPECT_THROW(scenario(R"({"version": 1, "steps": [{"expect": "ticks", "eq": 1, "if": 3}]})"), std::runtime_error);
    auto t = scenario(R"({"version": 1, "steps": [
        {"expect": "ticks", "eq": 99, "if": "no"}, {"expect": "ticks", "eq": 99, "if": "yes"},
        {"expect": "ticks", "eq": 0, "if": "yes"}, {"expect": "ticks", "eq": 0, "if": "nope"}]})");
    FakeHost h;
    while (!t.frame(h)) {}
    ASSERT_EQ(t.failures().size(), 2u);
    EXPECT_NE(t.failures()[0].find("expected 99"), std::string::npos);
    EXPECT_NE(t.failures()[1].find("if nope: unknown probe"), std::string::npos);
}

// `expected` appears in `all` in that order (other entries may sit between: a new registration needs no edit here).
bool inOrder(const std::vector<std::string>& all, const std::vector<std::string>& expected) {
    auto it = all.begin();
    for (const auto& e : expected)
        if ((it = std::find(it, all.end(), e)) == all.end()) return false;
    return true;
}

// The self-registered panels (Panel.hpp), in Window menu order: a registrar the link dropped, or a changed order key,
// shows here.
TEST(Registries, PanelsInWindowMenuOrder) {
    std::vector<std::string> ids;
    for (const auto& p : makePanels()) ids.push_back(p->id());
    EXPECT_EQ(std::set<std::string>(ids.begin(), ids.end()).size(), ids.size());
    EXPECT_TRUE(inOrder(ids, {"Viewport", "Outliner", "Details", "Content Browser", "Log", "World Settings", "History",
                              "Asset Inspector", "Import / Export", "Player", "Camera", "Triggers & Events", "Enemies",
                              "Runtime Stats", "Console", "Profiler", "Validation", "Rendering", "Lighting", "Environment",
                              "Water", "Placement", "Organize", "Levels", "Materials", "Interaction", "Event Graph",
                              "Animation", "Audio", "Effects", "Physics"}))
        << testing::PrintToString(ids);
}

// The self-registered editor-test modules (TestModule.hpp) in dispatch order; each step name belongs to one module.
TEST(Registries, TestModulesInDispatchOrder) {
    std::vector<std::string> names;
    std::set<std::string> steps;
    for (const auto& m : testModules()) {
        names.push_back(m.name);
        EXPECT_TRUE(m.step || m.probe) << m.name;
        for (const auto& s : m.steps) EXPECT_TRUE(steps.insert(s).second) << s << " in two modules";
    }
    EXPECT_TRUE(inOrder(names, {"pie", "edit", "content", "render", "water", "anim", "audio", "fx", "gameplay", "physics",
                                "level-tools", "organize", "levels"}))
        << testing::PrintToString(names);
    EXPECT_GE(steps.size(), 120u); // + the 15 core steps (EditorTest.cpp)
    // A module's step parses; its own check refuses bad arguments.
    EXPECT_NO_THROW(scenario(R"({"version": 1, "steps": [{"do": "graphics", "renderer": "vulkan"}]})"));
    EXPECT_THROW(scenario(R"({"version": 1, "steps": [{"do": "graphics"}]})"), std::runtime_error);
    EXPECT_THROW(scenario(R"({"version": 1, "steps": [{"do": "create", "objectId": 1}]})"), std::runtime_error);
}

TEST(LogCapture, KeepsTheNewestLinesWithStableNumbers) {
    LogCapture log;
    for (size_t i = 0; i < LogCapture::kKeep + 5; ++i) log.add("line " + std::to_string(i));
    std::vector<LogLine> out;
    EXPECT_EQ(log.fetch(LogCapture::kKeep + 3, out), LogCapture::kKeep + 5);
    ASSERT_EQ(out.size(), 2u);
    EXPECT_EQ(out[0].text, "line " + std::to_string(LogCapture::kKeep + 3));
    out.clear();
    log.fetch(0, out); // the first five are gone
    EXPECT_EQ(out.front().text, "line 5");
    EXPECT_EQ(severityOf("ou-game: warning: x"), Severity::Warning);
    EXPECT_EQ(severityOf("ou-game: load failed: y"), Severity::Error);
    EXPECT_EQ(severityOf("ou-game: tick 5 in unit"), Severity::Info);
}
