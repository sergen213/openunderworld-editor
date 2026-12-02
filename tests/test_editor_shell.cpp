// The editor shell's logic without a window: camera controls, the editor test runner, log capture lines.
#include <gtest/gtest.h>

#include <cmath>

#include "editor/EditorCamera.hpp"
#include "editor/EditorTest.hpp"
#include "editor/LogCapture.hpp"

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
