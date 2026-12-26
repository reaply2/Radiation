#pragma once
// Help while a graph is made: reads a typed sentence, says what usually comes
// next, fills in settings, repairs mistakes and explains events in words.
#include "script/node_list.h"

#include <functional>
#include <utility>

namespace spline {

// Where a new node goes, and what there is.
struct AssistPlace {
    const Graph* graph = nullptr;
    const ScriptCatalogue* catalogue = nullptr;
    const MapNames* names = nullptr; // may be null
    NodeId from = 0;                 // the node before the new one, or 0
    std::string block;               // for events, may be empty
};

// "wait 2 s, then play sound/x.wav" gives two nodes with their settings. Empty
// when the text is only words to search for.
std::vector<NodeOffer> understand(const std::vector<NodeOffer>& offers, std::string_view text, const AssistPlace& place);

// What people usually add after `from`, or which event this block usually has. Best first.
std::vector<const NodeOffer*> usually_next(const std::vector<NodeOffer>& offers, const AssistPlace& place, bool events);

// The same as plain names, for text. An event can have its parameter behind it.
std::vector<std::string> usual_events(std::string_view classname, std::string_view block);
std::vector<std::string> usual_actions(std::string_view after); // also names of flow nodes

// Fills empty names: the one used before in the same event, or the only one there is.
void fill_in(NodeOffer& offer, const AssistPlace& place);

// What the button for a fix says, or an empty string when there is none.
std::string fix_label(const GraphProblem& problem);
// Gives the node to look at. May be 0.
Result<NodeId> apply_fix(Graph& graph, const GraphProblem& problem);
// Repairs that take nothing away can be done for all mistakes at once.
bool fix_is_safe(const GraphProblem& problem);
// `check` looks at the graph again after each one, because one repair can change
// what is right for the next. Gives how many it did.
std::size_t repair_all(Graph& graph, const std::function<std::vector<GraphProblem>(const Graph&)>& check, std::size_t most = 100);

// From each node that tells something to run, to the events that it starts.
std::vector<std::pair<NodeId, NodeId>> told_events(const Graph& graph);
// "When it is told to (open): Wait 2 s. If hits is 3: ... Otherwise: ...", one line for each step.
std::string in_words(const Graph& graph, NodeId event, const ScriptCatalogue& catalogue);

} // namespace spline
