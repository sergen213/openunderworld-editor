#include "edit/History.hpp"

#include <algorithm>

namespace ou::edit {

namespace {
const std::string kNone;
}

void History::notify(Event e, const Transaction* t) {
    for (const auto& l : listeners_) l(e, t);
}

void History::push(Transaction t) {
    if (t.changes.empty()) return;
    if (pos_ < done_.size()) {
        if (savedValid_ && saved_ > pos_) savedValid_ = false; // the saved state was undone and is now unreachable
        done_.resize(pos_);
    }
    if (t.mergeKey && mergeOpen_ && pos_ > 0 && done_[pos_ - 1].mergeKey == t.mergeKey && !(savedValid_ && saved_ == pos_)) {
        Transaction& top = done_[pos_ - 1];
        for (auto& c : t.changes) {
            const auto it = std::ranges::find_if(top.changes, [&](const Change& o) { return o.unit == c.unit && o.section == c.section && o.key == c.key; });
            if (it != top.changes.end()) it->after = std::move(c.after);
            else top.changes.push_back(std::move(c));
        }
        notify(Event::Merged, &top);
        return;
    }
    mergeOpen_ = t.mergeKey != 0;
    done_.push_back(std::move(t));
    ++pos_;
    notify(Event::Pushed, &done_.back());
}

void History::collapse(size_t from, const std::string& label) {
    if (from >= pos_) return;
    Transaction& head = done_[from];
    head.label = label, head.mergeKey = 0;
    for (size_t i = from + 1; i < pos_; ++i)
        for (auto& c : done_[i].changes) {
            const auto it = std::ranges::find_if(head.changes, [&](const Change& o) { return o.unit == c.unit && o.section == c.section && o.key == c.key; });
            if (it != head.changes.end()) it->after = std::move(c.after);
            else head.changes.push_back(std::move(c));
        }
    const size_t removed = pos_ - from - 1;
    if (removed) {
        done_.erase(done_.begin() + long(from) + 1, done_.begin() + long(pos_));
        if (savedValid_) {
            if (saved_ > from && saved_ < pos_) savedValid_ = false; // the saved state was one of the folded steps
            else if (saved_ >= pos_) saved_ -= removed;
        }
        pos_ = from + 1;
    }
    mergeOpen_ = false;
    notify(Event::Merged, &done_[from]);
}

bool History::undo() {
    if (!canUndo()) return false;
    mergeOpen_ = false;
    const Transaction& t = done_[--pos_];
    if (apply_) apply_(t, true);
    notify(Event::Undone, &t);
    return true;
}

bool History::redo() {
    if (!canRedo()) return false;
    mergeOpen_ = false;
    const Transaction& t = done_[pos_++];
    if (apply_) apply_(t, false);
    notify(Event::Redone, &t);
    return true;
}

const std::string& History::undoLabel() const { return canUndo() ? done_[pos_ - 1].label : kNone; }
const std::string& History::redoLabel() const { return canRedo() ? done_[pos_].label : kNone; }

void History::markSaved() {
    saved_ = pos_, savedValid_ = true, mergeOpen_ = false;
    notify(Event::Saved, nullptr);
}

void History::clear() {
    done_.clear();
    pos_ = saved_ = 0, savedValid_ = true, mergeOpen_ = false;
    notify(Event::Cleared, nullptr);
}

} // namespace ou::edit
