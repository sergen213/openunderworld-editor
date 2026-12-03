// The Rendering panel's flag mapping (editor/RenderSettings.hpp): every flag it edits reads back what was set, and
// the preferences' JSON form restores a config exactly.
#include <gtest/gtest.h>

#include "editor/RenderSettings.hpp"

using namespace ou;

TEST(EditorRender, PreferencesRoundTripEveryFlag) {
    config::GraphicsConfig g;
    const std::pair<const char*, const char*> set[]{
        {"--preset", "enhanced"}, {"--shaders", "generic"}, {"--msaa", "2"}, {"--shadows", "off"}, {"--fxaa", "on"}, {"--hdr", "on"},
        {"--tonemap", "agx"}, {"--rt", "full"}, {"--rt-quality", "high"}, {"--rt-lights", "off"}, {"--rt-reflections", "on"}, {"--rt-gi", "off"},
        {"--ao", "rt"}, {"--ao-quality", "ultra"}, {"--water", "enhanced"}, {"--water-detail", "high"}, {"--water-color", "coral_lagoon"},
        {"--ocean", "procedural"}, {"--atmosphere", "high"}, {"--shafts", "off"}, {"--weather", "snow"}, {"--snow-accumulation", "off"},
        {"--fx", "off"}, {"--upscaler", "fsr"}, {"--fsr-quality", "balanced"}, {"--sharpness", "0.25"}, {"--frame-generation", "on"},
        {"--anti-lag", "on"}, {"--time-of-day", "cycle"}, {"--day-length", "48"}};
    ASSERT_EQ(std::size(set), editor::graphicsFlags().size());
    for (const auto& [f, v] : set) {
        ASSERT_EQ(editor::setGraphicsFlag(g, f, v), "") << f;
        EXPECT_EQ(editor::graphicsFlagValue(g, f), v) << f;
    }
    EXPECT_NO_THROW(config::resolve(g));
    config::GraphicsConfig back;
    for (const auto& [f, v] : editor::graphicsJson(g).items()) ASSERT_EQ(editor::setGraphicsFlag(back, f, v.get<std::string>()), "") << f;
    EXPECT_EQ(editor::graphicsJson(back), editor::graphicsJson(g));
    EXPECT_EQ(back.sharpness, 0.25f);
    EXPECT_EQ(back.rtReflections, std::optional(true));
}

TEST(EditorRender, DefaultClearsOnlyOverrides) {
    config::GraphicsConfig g;
    ASSERT_EQ(editor::setGraphicsFlag(g, "--shafts", "on"), "");
    ASSERT_EQ(editor::setGraphicsFlag(g, "--shafts", "default"), "");
    EXPECT_FALSE(g.lightShafts.has_value());
    ASSERT_EQ(editor::setGraphicsFlag(g, "--time-of-day", "default"), ""); // a real value there, not an unset override
    EXPECT_EQ(g.timeOfDay, "default");
    EXPECT_NE(editor::setGraphicsFlag(g, "--fxaa", "maybe"), "");
    EXPECT_NE(editor::setGraphicsFlag(g, "--no-such-flag", "1"), "");
}
