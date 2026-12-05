// History::collapse: an agent's turn becomes one undo entry.
#include <gtest/gtest.h>

#include "edit/History.hpp"

using namespace ou::edit;

namespace {
Transaction t(const std::string& label, const std::string& key, int before, int after) {
    Transaction x;
    x.label = label;
    x.changes.push_back({"u", "s", key, before, after});
    return x;
}
} // namespace

TEST(HistoryCollapse, FoldsTheStepsIntoOneNamedEntryThatUndoesAndRedoesAsAWhole) {
    History h;
    std::map<std::string, int> doc{{"a", 0}, {"b", 0}};
    h.setApplier([&](const Transaction& tx, bool undo) {
        if (undo) for (auto it = tx.changes.rbegin(); it != tx.changes.rend(); ++it) doc[it->key] = it->before.get<int>();
        else for (const auto& c : tx.changes) doc[c.key] = c.after.get<int>();
    });
    h.push(t("user", "a", 0, 1)), doc["a"] = 1;
    h.push(t("m1", "a", 1, 2)), doc["a"] = 2;
    h.push(t("m2", "b", 0, 5)), doc["b"] = 5;
    h.push(t("m3", "a", 2, 3)), doc["a"] = 3;
    h.collapse(1, "Agent: do it");
    EXPECT_EQ(h.size(), 2u);
    EXPECT_EQ(h.position(), 2u);
    EXPECT_EQ(h.undoLabel(), "Agent: do it");
    ASSERT_TRUE(h.undo());
    EXPECT_EQ(doc["a"], 1); // back to the user's state, in one step
    EXPECT_EQ(doc["b"], 0);
    EXPECT_EQ(h.undoLabel(), "user");
    ASSERT_TRUE(h.redo());
    EXPECT_EQ(doc["a"], 3);
    EXPECT_EQ(doc["b"], 5);
}

TEST(HistoryCollapse, KeepsTheSavedStateHonest) {
    History h;
    h.push(t("a", "k", 0, 1));
    h.push(t("b", "k", 1, 2));
    h.push(t("c", "k", 2, 3));
    h.markSaved(); // saved after 'c'
    h.collapse(0, "all");
    EXPECT_FALSE(h.dirty()); // the state at the end is still the saved one
    h.undo();
    EXPECT_TRUE(h.dirty());

    History g;
    g.push(t("a", "k", 0, 1));
    g.markSaved(); // saved between the two steps that get folded
    g.push(t("b", "k", 1, 2));
    g.collapse(0, "all");
    EXPECT_TRUE(g.dirty()); // the saved state no longer exists as a position
    g.undo();
    EXPECT_TRUE(g.dirty());
}

TEST(HistoryCollapse, NoStepsNoChange) {
    History h;
    h.push(t("a", "k", 0, 1));
    h.collapse(1, "x"); // nothing at or after 1
    EXPECT_EQ(h.size(), 1u);
    EXPECT_EQ(h.undoLabel(), "a");
}
