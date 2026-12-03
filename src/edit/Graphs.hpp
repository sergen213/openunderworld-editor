// Event graph editing (docs/event-graph.md): the project's per-unit graphs (Project::graph, the engine's schema
// game/EventGraph.hpp) changed through Commands::setGraph, so every edit is one undoable transaction.
#pragma once

#include "edit/Commands.hpp"
#include "game/EventGraph.hpp"

#include <functional>
#include <string>

namespace ou::edit {

// `unit`'s graph in the project, parsed; an empty graph of `unit` when it has none.
game::graph::Graph loadGraph(const Project& p, const std::string& unit);
// Edits a copy of `unit`'s graph with `change` (returns why not, "" = changed) and commits it with `label`. A graph
// left with no node is removed (its file goes at the next save). `mergeKey` != 0 folds successive edits (a node drag).
Result editGraph(Commands& c, const Project& p, const std::string& unit, std::string label,
                 const std::function<std::string(game::graph::Graph&)>& change, uint64_t mergeKey = 0);

int nextNodeId(const game::graph::Graph& g);                     // one past the highest id
bool removeNode(game::graph::Graph& g, int id);                  // the node and every link of it; false: no such node
bool removeLink(game::graph::Graph& g, const game::graph::Link& l);

} // namespace ou::edit
