#include "edit/Graphs.hpp"

#include <algorithm>

namespace ou::edit {

namespace gg = game::graph;

gg::Graph loadGraph(const Project& p, const std::string& unit) {
    const json j = p.graph(unit);
    if (j.is_null()) return gg::Graph{unit, {}, {}};
    return gg::fromJson(j);
}

Result editGraph(Commands& c, const Project& p, const std::string& unit, std::string label,
                 const std::function<std::string(gg::Graph&)>& change, uint64_t mergeKey) {
    gg::Graph g;
    try {
        g = loadGraph(p, unit);
    } catch (const std::exception& e) {
        return {false, e.what()};
    }
    if (const std::string why = change(g); !why.empty()) return {false, why};
    return c.setGraph(unit, g.nodes.empty() ? json() : gg::toJson(g), std::move(label), mergeKey);
}

int nextNodeId(const gg::Graph& g) {
    int id = 0;
    for (const auto& n : g.nodes) id = std::max(id, n.id);
    return id + 1;
}

bool removeNode(gg::Graph& g, int id) {
    if (!std::erase_if(g.nodes, [&](const gg::Node& n) { return n.id == id; })) return false;
    std::erase_if(g.links, [&](const gg::Link& l) { return l.from.node == id || l.to.node == id; });
    return true;
}

bool removeLink(gg::Graph& g, const gg::Link& l) { return std::erase(g.links, l) > 0; }

} // namespace ou::edit
