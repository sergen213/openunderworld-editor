// Undo / redo (docs/ARCHITECTURE.md §4 "Transactions and undo"): every editor command is one Transaction of reversible
// Changes, each the before / after record of one document key. Gizmo drags merge into one transaction by mergeKey.
#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ou::edit {

struct Change {
    std::string unit, section, key; // Document::get / set address
    nlohmann::json before, after;   // null = absent
};

struct Transaction {
    std::string label;
    std::vector<Change> changes;
    uint64_t mergeKey = 0; // non-zero: a following push with the same key folds into this one (one drag = one undo)
};

class History {
public:
    enum class Event { Pushed, Merged, Undone, Redone, Saved, Cleared };
    // Applies a transaction's values: `undo` = write every change's `before` (in reverse), else every `after`.
    using Applier = std::function<void(const Transaction&, bool undo)>;
    using Listener = std::function<void(Event, const Transaction*)>;

    void setApplier(Applier a) { apply_ = std::move(a); }
    void subscribe(Listener l) { listeners_.push_back(std::move(l)); }

    // Records an already applied transaction; drops the redo branch. A change of a key the merged-into transaction
    // already holds keeps its first `before`. Merging never folds into the saved state.
    void push(Transaction t);
    bool undo();
    bool redo();
    bool canUndo() const { return pos_ > 0; }
    bool canRedo() const { return pos_ < done_.size(); }
    const std::string& undoLabel() const; // empty when none
    const std::string& redoLabel() const;
    // Folds the applied transactions [from, position()) into one named `label` (an agent's turn: one undo takes it all
    // back). The documents are not touched, only how the steps are recorded: undoing it writes every change's first
    // `before`, redoing every last `after`. No-op when `from` is not below position(). Listeners see Event::Merged.
    void collapse(size_t from, const std::string& label);
    void endMerge() { mergeOpen_ = false; } // the drag ended: the next push with the same key starts a new transaction

    void markSaved();
    bool dirty() const { return !savedValid_ || saved_ != pos_; }
    void clear(); // project closed

    size_t size() const { return done_.size(); }
    size_t position() const { return pos_; }
    const Transaction& at(size_t i) const { return done_.at(i); } // [0, position()) applied, the rest undone

private:
    void notify(Event e, const Transaction* t);
    std::vector<Transaction> done_; // [0, pos_) applied, [pos_, size) undone (redo branch)
    size_t pos_ = 0;
    size_t saved_ = 0;
    bool savedValid_ = true; // false once the saved state was in a dropped redo branch
    bool mergeOpen_ = false;
    Applier apply_;
    std::vector<Listener> listeners_;
};

} // namespace ou::edit
