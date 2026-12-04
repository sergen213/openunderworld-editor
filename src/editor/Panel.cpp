#include "editor/Panel.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace ou::editor {
namespace {

using Entry = std::pair<int, std::unique_ptr<Panel> (*)()>;

std::vector<Entry>& registry() { // function-local: registrations run during static initialisation
    static std::vector<Entry> entries;
    return entries;
}

} // namespace

PanelRegistration::PanelRegistration(int order, std::unique_ptr<Panel> (*make)()) {
    auto& r = registry();
    const auto at = std::ranges::lower_bound(r, order, {}, &Entry::first);
    if (at != r.end() && at->first == order) { // two panels merged with one order: the Window menu would be ambiguous
        std::fprintf(stderr, "ou-editor: two panels registered with order %d\n", order);
        std::abort();
    }
    r.insert(at, {order, make});
}

std::vector<std::unique_ptr<Panel>> makePanels() {
    std::vector<std::unique_ptr<Panel>> panels;
    for (const auto& [order, make] : registry()) panels.push_back(make());
    return panels;
}

} // namespace ou::editor
