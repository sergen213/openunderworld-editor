// edit::validate (the Validation panel's checks) on synthetic input.
#include "edit/Validation.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace fs = std::filesystem;
using namespace ou;
using namespace ou::edit;

namespace {

Instance at(const std::string& unit, int32_t uid, glm::vec3 p) {
    Instance i;
    i.key = {unit, Kind::Intro, uid};
    i.world[3] = glm::vec4(p, 1);
    return i;
}

size_t count(const std::vector<Issue>& v, const std::string& check) {
    return size_t(std::ranges::count_if(v, [&](const Issue& i) { return i.check == check; }));
}

} // namespace

TEST(Validation, TransformsBoundsAndDuplicateUids) {
    std::vector<Instance> inst{at("a", 1, {0, 0, 0}), at("a", 2, {50000, 0, 0}), at("a", 3, {0, 0, 0}), at("b", 4, {1e9f, 0, 0})};
    inst[2].world[1][1] = NAN;
    ValidationInput in;
    in.instances = &inst;
    in.unitBounds["a"] = {glm::vec3(-1000), glm::vec3(1000)}; // "b" has none: not checked
    in.unitUids = {{"a", {1, 2, 3}}, {"b", {4, 1}}};
    const auto v = validate(in);
    ASSERT_EQ(count(v, "non-finite"), 1u);
    EXPECT_EQ(std::ranges::find(v, "non-finite", &Issue::check)->key->id, 3);
    ASSERT_EQ(count(v, "outside-unit"), 1u) << "only intro 2: margin 2000 keeps 1000..3000 in, b has no bounds";
    EXPECT_EQ(std::ranges::find(v, "outside-unit", &Issue::check)->key->id, 2);
    ASSERT_EQ(count(v, "duplicate-uid"), 1u);
    EXPECT_NE(std::ranges::find(v, "duplicate-uid", &Issue::check)->text.find("placed 2 times (a, b)"), std::string::npos);
}

TEST(Validation, DeletedButReferenced) {
    const fs::path root = fs::temp_directory_path() / ("ou-edit-validation-" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root / "game");
    {
        Project p = Project::create(root / "proj", "V", root / "game");
        Document& d = p.document("a");
        d.set("intros", "5", {{"deleted", true}});
        d.set("intros", "6", {{"position", {1, 2, 3}}});
        const int32_t copy = formats::editorUid(1);
        d.set("added", std::to_string(copy), {{"uid", copy}, {"copyOf", 5}, {"objectId", 1}});
        d.set("editor", "intro:5", {{"label", "gone"}});
        p.document("b").set("added", std::to_string(copy), {{"uid", copy}, {"objectId", 1}});
        std::vector<Instance> inst{at("a", 7, {0, 0, 0}), at("a", copy, {0, 0, 0})};
        ValidationInput in;
        in.instances = &inst;
        in.project = &p;
        in.references = {{7, {6, 5}}};
        const auto v = validate(in);
        ASSERT_EQ(count(v, "deleted-referenced"), 3u) << "the copy, the metadata, intro 7's reference";
        bool copyFound = false, refFound = false;
        for (const Issue& i : v) {
            if (i.check != "deleted-referenced") continue;
            copyFound |= i.key && i.key->id == copy && i.level == Issue::Level::Warning;
            refFound |= i.key && i.key->id == 7 && i.level == Issue::Level::Error;
        }
        EXPECT_TRUE(copyFound);
        EXPECT_TRUE(refFound);
        ASSERT_EQ(count(v, "duplicate-uid"), 1u) << "the editor uid added by a and b";
    }
    fs::remove_all(root);
}
