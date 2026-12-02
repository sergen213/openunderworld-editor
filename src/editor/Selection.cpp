#include "editor/Selection.hpp"

#include <algorithm>

namespace ou::editor {

void Selection::insert(const edit::Key& k) {
    if (!set_.insert(k).second) std::erase(keys_, k);
    keys_.push_back(k);
}

void Selection::changed() {
    ++version_;
    for (const auto& l : listeners_) l();
}

void Selection::select(const edit::Key& k) {
    if (keys_.size() == 1 && keys_[0] == k && unit_.empty()) return;
    keys_.clear(), set_.clear(), unit_.clear();
    insert(k);
    changed();
}

void Selection::add(const edit::Key& k) {
    if (primary() && *primary() == k && unit_.empty()) return;
    unit_.clear();
    insert(k);
    changed();
}

void Selection::toggle(const edit::Key& k) {
    unit_.clear();
    if (set_.erase(k)) std::erase(keys_, k);
    else insert(k);
    changed();
}

void Selection::range(std::span<const edit::Key> order, const edit::Key& to) {
    const auto at = [&](const edit::Key& k) { return std::ranges::find(order, k); };
    const auto from = primary() ? at(*primary()) : order.end(), end = at(to);
    if (from == order.end() || end == order.end()) return select(to);
    unit_.clear();
    const auto [lo, hi] = std::minmax(from, end);
    for (auto it = lo; it <= hi; ++it)
        if (it != end) insert(*it);
    insert(to); // primary
    changed();
}

void Selection::selectUnit(std::string unit) {
    if (keys_.empty() && unit_ == unit) return;
    keys_.clear(), set_.clear(), unit_ = std::move(unit);
    changed();
}

void Selection::clear() {
    if (empty()) return;
    keys_.clear(), set_.clear(), unit_.clear();
    changed();
}

void Selection::retain(const std::function<bool(const edit::Key&)>& keep) {
    const size_t before = keys_.size();
    std::erase_if(keys_, [&](const edit::Key& k) { return !keep(k) && (set_.erase(k), true); });
    if (keys_.size() != before) changed();
}

} // namespace ou::editor
