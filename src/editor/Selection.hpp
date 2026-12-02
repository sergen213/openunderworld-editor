// The editor's selection (docs/ARCHITECTURE.md §5): an ordered set of placed instances (edit::Key) with a primary (the
// last one picked: the Details panel and Focus act on it), or one loaded unit. Listeners hear every change.
#pragma once

#include <functional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "edit/Key.hpp"

namespace ou::editor {

class Selection {
public:
    using Listener = std::function<void()>;

    void select(const edit::Key& k);         // only k
    void add(const edit::Key& k);            // k joins (becomes primary)
    void toggle(const edit::Key& k);         // in or out (Ctrl+click); in = primary
    // Shift+click: the keys of `order` (the list as shown) from the primary to `to`, inclusive, join the selection; `to`
    // becomes primary. Without a primary in `order`, select(to).
    void range(std::span<const edit::Key> order, const edit::Key& to);
    void selectUnit(std::string unit); // a loaded unit instead of instances
    void clear();
    // Drops keys `keep` says no to (instances gone with their unit); primary falls back to the newest kept.
    void retain(const std::function<bool(const edit::Key&)>& keep);

    bool empty() const { return keys_.empty() && unit_.empty(); }
    bool contains(const edit::Key& k) const { return set_.contains(k); }
    const std::vector<edit::Key>& keys() const { return keys_; } // oldest first
    const edit::Key* primary() const { return keys_.empty() ? nullptr : &keys_.back(); }
    const std::string& unit() const { return unit_; }
    uint64_t version() const { return version_; } // bumps on every change

    void subscribe(Listener l) { listeners_.push_back(std::move(l)); }

private:
    void insert(const edit::Key& k); // at the end (primary), moved there if present
    void changed();
    std::vector<edit::Key> keys_;
    std::set<edit::Key> set_;
    std::string unit_;
    uint64_t version_ = 0;
    std::vector<Listener> listeners_;
};

} // namespace ou::editor
