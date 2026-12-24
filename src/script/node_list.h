#pragma once
// Everything that can be added to a graph, with plain names, and the search for it.
#include "script/graph.h"

#include <string>
#include <vector>

namespace spline {

struct NodeOffer {
    NodeKind kind = NodeKind::action;
    std::string name;  // as in the script
    std::string title; // in plain words
    std::string group, text, example;
    std::vector<std::string> args; // to begin with
    std::vector<ScriptArg> settings;
    bool original = true, legacy = true;
    bool never = false; // the game never uses it
    bool in(GameKind game) const { return game == GameKind::et260b ? original : legacy; }

    std::string words; // for the search, in small letters
    GraphNode make() const;
};
// Events, actions in each of their forms, flow nodes and the functions of this graph.
std::vector<NodeOffer> node_offers(const ScriptCatalogue& catalogue, const Graph* graph = nullptr);
// Best first. All words must fit, but only their beginnings. Nothing gives all.
std::vector<const NodeOffer*> search_nodes(const std::vector<NodeOffer>& offers, std::string_view query);

// "When dynamite is planted", or the name when the catalogue does not know it.
std::string node_title(const GraphNode& node, const ScriptCatalogue& catalogue);
// A value as people say it, such as "Axis" for 0 or "1.5 s" for 1500.
std::string value_words(const ScriptArg* arg, const std::string& value);
// The settings in a few words, such as "gate_open  60  wait".
std::string node_summary(const GraphNode& node, const ScriptCatalogue& catalogue);

// Moves these nodes into a new function, and calls it in their place. They
// must have one way in and at most one way out. Gives the call.
Result<NodeId> make_function(Graph& graph, const std::vector<NodeId>& nodes, const std::string& name);
// Takes nodes out and joins what was before them with what comes after.
void remove_and_join(Graph& graph, const std::vector<NodeId>& nodes);
// Checks a name for a number or a function. The empty string when it is good.
std::string bad_name(const Graph& graph, std::string_view name);

// Nodes as text for the clipboard, and back at another place. Gives the new nodes.
std::string copy_nodes(const Graph& graph, const std::vector<NodeId>& nodes);
Result<std::vector<NodeId>> paste_nodes(Graph& graph, std::string_view text, float x, float y, const std::string& function);

} // namespace spline
