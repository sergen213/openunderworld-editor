// Sound emitter overrides (formats::SfxMarkerOverride, audio::applySfxOverrides, Commands::setSfxMarker) and the effect
// data the Effects panel shows, on the real game data (skipped without OU_GAME_DIR; run with absolute scratch XDG dirs
// and TMPDIR).
#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include "audio/SfxOverrides.hpp"
#include "edit/Commands.hpp"
#include "fx/Fx.hpp"
#include "game/Game.hpp"

using namespace ou;
namespace fs = std::filesystem;

namespace {

const char* gameDir() { return std::getenv("OU_GAME_DIR"); }

struct ClearOverrides {
    ~ClearOverrides() { formats::clearUnitOverrides(); }
};

std::shared_ptr<const cdc::Drm> unitDrm(const cdc::BigfileSet& bf, const std::string& unit) {
    auto bytes = bf.read("pc-w\\" + unit + ".drm");
    return bytes ? std::make_shared<const cdc::Drm>(cdc::parseDrm(std::move(*bytes))) : nullptr;
}

} // namespace

TEST(AudioReal, SfxMarkerOverridesRoundTripAndApply) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const auto drm = unitDrm(bf, "l2_cliffhall");
    ASSERT_TRUE(drm);
    const auto original = audio::parseSfxMarkers(*drm);
    ASSERT_GE(original.size(), 2u);
    const audio::SfxMarker& m0 = original[0];
    ASSERT_FALSE(m0.triggers.empty());
    EXPECT_EQ(m0.triggers[0].condition, audio::SfxTrigger::Enter);

    formats::UnitOverrides o;
    formats::SfxMarkerOverride e{m0.id, {m0.position.x, m0.position.y, m0.position.z}, std::array<float, 3>{1, 2, 3}, {{0, 777.f}}};
    o.sfxMarkers[0] = e;
    o.sfxMarkers[1] = {original[1].id + 1, {0, 0, 0}, std::array<float, 3>{9, 9, 9}, {}}; // made for other data
    o.sfxMarkers[99] = e;
    EXPECT_FALSE(o.empty());
    const auto [unit, back] = formats::overridesFromJson(formats::overridesToJson("l2_cliffhall", o));
    EXPECT_EQ(unit, "l2_cliffhall");
    EXPECT_TRUE(back == o) << "JSON round trip";

    auto markers = original;
    const auto skipped = audio::applySfxOverrides(markers, back);
    EXPECT_EQ(skipped.size(), 2u) << "the mismatched record and the index past the list";
    EXPECT_EQ(markers[0].position, glm::vec3(1, 2, 3));
    EXPECT_FLOAT_EQ(markers[0].triggers[0].radius, 777.f);
    EXPECT_EQ(markers[1].position, original[1].position) << "not the record the override was made for: unchanged";
    EXPECT_THROW(formats::overridesFromJson(R"({"schema":"ou-unit-overrides","version":1,"unit":"u","sfxMarkers":{"0":{"id":1,"original":[0,0,0],"radius":{"0":-5}}}})"),
                 cdc::FormatError);
}

TEST(AudioReal, SetSfxMarkerIsUndoablePublishedAndSaved) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const ClearOverrides clear;
    const auto drm = unitDrm(bf, "l2_cliffhall");
    ASSERT_TRUE(drm);
    const auto original = audio::parseSfxMarkers(*drm);
    ASSERT_FALSE(original.empty());
    const fs::path dir = fs::temp_directory_path() / ("ou-audio-test-" + std::to_string(::getpid()));
    fs::remove_all(dir);
    {
        edit::Project p = edit::Project::create(dir, "A", dir / "nogame");
        edit::History h;
        edit::Commands c(p, h, edit::originalUnits(bf));
        c.attach(nullptr, &bf); // publishes to the registry GameSound reads (no World: nothing to re-enter)
        const glm::vec3 o = original[0].position;
        const nlohmann::json rec = {{"id", original[0].id}, {"original", {o.x, o.y, o.z}}, {"position", {o.x + 500, o.y, o.z}}, {"radius", {{"0", 3000}}}};
        ASSERT_TRUE(c.setSfxMarker("l2_cliffhall", 0, rec, "Move emitter").ok);
        EXPECT_FALSE(c.setSfxMarker("l2_cliffhall", 1, {{"id", 1}}, "Bad").ok) << "a record the engine cannot read is refused";
        EXPECT_EQ(h.size(), 1u);

        const auto published = [&] {
            auto markers = original;
            const auto reg = formats::unitOverrides();
            const formats::UnitOverrides* u = reg ? reg->find(*drm) : nullptr;
            if (u) audio::applySfxOverrides(markers, *u);
            return markers;
        };
        EXPECT_FLOAT_EQ(published()[0].position.x, o.x + 500) << "published to the registry GameSound reads";
        EXPECT_FLOAT_EQ(published()[0].triggers[0].radius, 3000);
        EXPECT_TRUE(c.undo());
        EXPECT_FLOAT_EQ(published()[0].position.x, o.x);
        EXPECT_TRUE(c.redo());
        EXPECT_FLOAT_EQ(published()[0].position.x, o.x + 500);
        p.save(edit::originalUnits(bf));
    }
    const auto loaded = formats::loadOverrides(dir / "levels");
    ASSERT_TRUE(loaded.contains("l2_cliffhall"));
    ASSERT_TRUE(loaded.at("l2_cliffhall").sfxMarkers.contains(0));
    EXPECT_FLOAT_EQ((*loaded.at("l2_cliffhall").sfxMarkers.at(0).position)[0], original[0].position.x + 500);
    const edit::Project reopened = edit::Project::open(dir);
    EXPECT_EQ(reopened.overrides().at("l2_cliffhall").sfxMarkers.size(), 1u);
    fs::remove_all(dir);
}

TEST(FxReal, CliffclimbWaterfallEffectsDecode) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    fx::Library lib(bf);
    const auto f = lib.get("fx_waterfall_cliffclimb_ist");
    ASSERT_TRUE(f);
    EXPECT_EQ(f->particles.size(), 19u);
    int birth = 0;
    for (const auto& e : f->events) birth += e.event == 0 && e.effect();
    EXPECT_EQ(birth, 12);
    for (const auto& p : f->particles) {
        EXPECT_GE(p.keys.size(), 2u);
        EXPECT_GE(p.life, 1);
    }
    // what the preview does: the birth records on a System as an editor owner, advanced by ticks, then stopped
    fx::System sys;
    const glm::mat4 at = glm::translate(glm::mat4(1), glm::vec3(-21386.2f, -1175.65f, 5745.4f));
    EXPECT_GT(sys.startBirth(f, at, 0x7E0FFEC7), 0);
    for (int i = 0; i < 120; ++i) sys.tick(glm::vec3(-21386.2f, -3000, 5745.4f));
    EXPECT_TRUE(sys.hasOwner(0x7E0FFEC7));
    EXPECT_GT(sys.particleCount(), 0u);
    // an editor-local copy with a higher rate spawns more over the same time
    auto copy = std::make_shared<fx::ObjectFx>(*f);
    for (auto& p : copy->particles) p.rate = p.rate > 0 ? p.rate * 4 : p.rate;
    fx::System a, b;
    a.startBirth(f, at, 1), b.startBirth(copy, at, 1);
    for (int i = 0; i < 60; ++i) a.tick(glm::vec3(-21386.2f, -3000, 5745.4f)), b.tick(glm::vec3(-21386.2f, -3000, 5745.4f));
    EXPECT_GT(b.particleCount(), a.particleCount());
    sys.stopOwner(0x7E0FFEC7);
    for (int i = 0; i < 1200 && sys.hasOwner(0x7E0FFEC7); ++i) sys.tick(glm::vec3(-21386.2f, -3000, 5745.4f));
    EXPECT_FALSE(sys.hasOwner(0x7E0FFEC7)) << "stopped: the live particles finish";
}
