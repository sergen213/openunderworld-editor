// Event graphs without game data: the engine's schema (game/EventGraph.hpp) round trip and validation, graph edits as
// undoable transactions, project files (save / open / remove / autosave recovery), the override loader skipping them.
#include "edit/Graphs.hpp"
#include "edit/Project.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <filesystem>
#include <fstream>

using namespace ou;
using namespace ou::edit;
namespace gg = game::graph;
namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / ("ou-graph-test-" + std::to_string(::getpid()) + "-" + name)) {
        fs::remove_all(path);
    }
    ~TempDir() { fs::remove_all(path); }
};

OriginalUnits none() {
    return [](const std::string&) -> std::optional<formats::Unit> { return std::nullopt; };
}

// "when Lara enters trigger 3852, once: hide 3829, then count"
gg::Graph enterHide() {
    gg::Graph g{"u1", {}, {}};
    g.nodes.push_back(gg::makeNode(1, "event.enter", {0, 0}));
    g.nodes[0].params["uid"] = 3852;
    g.nodes.push_back(gg::makeNode(2, "logic.once", {200, 0}));
    g.nodes.push_back(gg::makeNode(3, "action.hide", {400, 0}));
    g.nodes[2].params["uid"] = 3829;
    g.nodes.push_back(gg::makeNode(4, "cond.flag", {400, 200}));
    g.nodes.push_back(gg::makeNode(5, "logic.not", {600, 200}));
    g.links = {{{1, "out"}, {2, "in"}}, {{2, "out"}, {3, "in"}}, {{3, "out"}, {5, "in"}}, {{4, "value"}, {5, "a"}}};
    return g;
}

} // namespace

TEST(Graph, EveryNodeTypeRoundTrips) {
    gg::Graph g{"u1", {}, {}};
    int id = 1;
    for (const auto& s : gg::nodeSpecs()) g.nodes.push_back(gg::makeNode(id++, s.type, {float(id) * 10, 5}));
    g.nodes[0].comment = "start";
    const json j = gg::toJson(g);
    const gg::Graph back = gg::fromJson(j);
    EXPECT_EQ(back.nodes.size(), gg::nodeSpecs().size());
    EXPECT_EQ(gg::toJson(back), j);
    EXPECT_EQ(back.nodes[0].comment, "start");
    // absent params get their defaults
    json sparse = j;
    sparse["nodes"][1]["params"] = json::object();
    EXPECT_EQ(gg::toJson(gg::fromJson(sparse)), j);
    const gg::Graph eh = gg::fromJson(gg::toJson(enterHide()));
    EXPECT_EQ(eh.links.size(), 4u);
    EXPECT_EQ(eh.node(3)->params["uid"], 3829);
}

TEST(Graph, InvalidGraphsAreRefused) {
    const json good = gg::toJson(enterHide());
    const auto refused = [&](const std::function<void(json&)>& f, const char* what) {
        json j = good;
        f(j);
        EXPECT_THROW(gg::fromJson(j), std::runtime_error) << what;
    };
    refused([](json& j) { j["schema"] = "x"; }, "schema");
    refused([](json& j) { j["version"] = gg::kVersion + 1; }, "newer version");
    refused([](json& j) { j["nodes"][0]["type"] = "event.nope"; }, "unknown type");
    refused([](json& j) { j["nodes"][1]["id"] = 1; }, "duplicate id");
    refused([](json& j) { j["nodes"][0]["params"]["uid"] = "x"; }, "param type");
    refused([](json& j) { j["nodes"][0]["params"]["bogus"] = 1; }, "unknown param");
    refused([](json& j) { j["nodes"][3]["params"]["name"] = 4; }, "text param");
    refused([](json& j) { j["links"].push_back({{"from", {1, "out"}}, {"to", {5, "a"}}}); }, "exec into a bool input");
    refused([](json& j) { j["links"].push_back({{"from", {1, "out"}}, {"to", {2, "in"}}}); }, "duplicate link");
    refused([](json& j) { j["links"].push_back({{"from", {4, "value"}}, {"to", {5, "a"}}}); }, "second link into a bool input");
    refused([](json& j) { j["links"].push_back({{"from", {1, "out"}}, {"to", {9, "in"}}}); }, "missing node");
    refused([](json& j) { j["links"].push_back({{"from", {3, "nope"}}, {"to", {2, "reset"}}}); }, "missing pin");
    gg::Graph g = enterHide();
    EXPECT_EQ(gg::checkLink(g, {{2, "out"}, {2, "in"}}), "a node cannot link to itself");
    EXPECT_EQ(gg::checkLink(g, {{3, "out"}, {2, "reset"}}), "");
}

TEST(Graph, EditsAreUndoableAndSaved) {
    TempDir t("edits");
    Project p = Project::create(t.path, "G", t.path / "nogame");
    History h;
    Commands c(p, h, none());
    const auto add = [&](const char* type) {
        return editGraph(c, p, "u1", std::string("Add ") + type, [&](gg::Graph& g) {
            g.nodes.push_back(gg::makeNode(nextNodeId(g), type));
            return std::string();
        });
    };
    ASSERT_TRUE(add("event.enter").ok);
    ASSERT_TRUE(add("action.hide").ok);
    ASSERT_TRUE(editGraph(c, p, "u1", "Link", [](gg::Graph& g) { return g.links.push_back({{1, "out"}, {2, "in"}}), std::string(); }).ok);
    const auto bad = editGraph(c, p, "u1", "Bad", [](gg::Graph& g) { return g.links.push_back({{1, "out"}, {2, "a"}}), std::string(); });
    EXPECT_FALSE(bad.ok) << "an invalid graph is refused";
    EXPECT_FALSE(editGraph(c, p, "u1", "Refused", [](gg::Graph&) { return std::string("no"); }).ok);
    ASSERT_TRUE(editGraph(c, p, "u1", "Set", [](gg::Graph& g) { return g.nodes[1].params["hidden"] = false, std::string(); }).ok);
    EXPECT_EQ(h.size(), 4u) << "refused edits leave no transaction";
    EXPECT_EQ(loadGraph(p, "u1").nodes[1].params["hidden"], false);

    EXPECT_TRUE(c.undo());
    EXPECT_EQ(loadGraph(p, "u1").nodes[1].params["hidden"], true);
    EXPECT_TRUE(c.undo());
    EXPECT_TRUE(loadGraph(p, "u1").links.empty());
    EXPECT_TRUE(c.undo());
    EXPECT_TRUE(c.undo());
    EXPECT_TRUE(p.graph("u1").is_null()) << "undone to before the first node: no graph";
    const uint64_t version = p.graphsVersion();
    for (int i = 0; i < 4; ++i) EXPECT_TRUE(c.redo());
    EXPECT_GT(p.graphsVersion(), version);
    const gg::Graph g = loadGraph(p, "u1");
    ASSERT_EQ(g.nodes.size(), 2u);
    EXPECT_EQ(g.links.size(), 1u);
    EXPECT_EQ(g.nodes[1].params["hidden"], false);

    // saved as levels/u1.graph.json, read back by open; the engine's override loader skips it
    p.save(none());
    const fs::path file = t.path / "levels" / "u1.graph.json";
    ASSERT_TRUE(fs::exists(file));
    EXPECT_TRUE(formats::loadOverrides(t.path / "levels").empty());
    Project q = Project::open(t.path);
    EXPECT_EQ(q.graph("u1"), p.graph("u1"));
    EXPECT_TRUE(q.documents().empty()) << "a graph file is no override document";

    // removing every node removes the graph; the save deletes its file
    ASSERT_TRUE(editGraph(c, p, "u1", "Delete", [](gg::Graph& gr) { return removeNode(gr, 1) && removeNode(gr, 2) ? "" : "missing"; }).ok);
    EXPECT_TRUE(p.graph("u1").is_null());
    p.save(none());
    EXPECT_FALSE(fs::exists(file));
    EXPECT_TRUE(c.undo());
    EXPECT_EQ(loadGraph(p, "u1").nodes.size(), 2u);
}

TEST(Graph, AutosaveRecoveryAndRefusedFiles) {
    TempDir t("autosave");
    Project p = Project::create(t.path, "A", t.path / "nogame");
    p.setGraph("u1", gg::toJson(enterHide()));
    p.save(none());
    EXPECT_TRUE(p.recoverable().empty());
    gg::Graph changed = enterHide();
    ASSERT_TRUE(removeNode(changed, 5));
    p.setGraph("u1", gg::toJson(changed));
    p.autosave();
    EXPECT_EQ(p.recoverable(), std::vector<std::string>{"u1"});
    Project q = Project::open(t.path);
    EXPECT_EQ(loadGraph(q, "u1").nodes.size(), 5u);
    q.recover("u1");
    EXPECT_EQ(loadGraph(q, "u1").nodes.size(), 4u);
    EXPECT_TRUE(q.documents().empty()) << "only the graph was newer";

    // a graph naming another unit, or an invalid one, refuses to open (nothing half loaded)
    json other = gg::toJson(enterHide());
    other["unit"] = "u2";
    std::ofstream(t.path / "levels" / "u1.graph.json") << other.dump();
    EXPECT_THROW(Project::open(t.path), ProjectError);
    std::ofstream(t.path / "levels" / "u1.graph.json") << R"({"schema":"ou-event-graph","version":1,"unit":"u1","nodes":[{"id":1,"type":"zzz"}]})";
    EXPECT_THROW(Project::open(t.path), ProjectError);
    // and a project with an invalid graph does not save
    Project r = Project::create(t.path / "r", "R", t.path / "nogame");
    r.setGraph("u1", json{{"schema", "ou-event-graph"}, {"version", 1}, {"unit", "u1"}, {"nodes", {{{"id", 1}, {"type", "zzz"}}}}});
    EXPECT_THROW(r.save(none()), ProjectError);
}
