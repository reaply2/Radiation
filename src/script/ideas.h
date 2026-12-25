#pragma once
// Whole scripts that this map could use, found by looking at its things: a door
// that nothing opens, a mover that never moves, a goal that nobody wins with.
#include "map/document.h"
#include "script/graph.h"

namespace spline {

struct ScriptIdea {
    struct Name { // a thing that needs one first
        ObjectId id = 0;
        std::string key, value;
    };
    std::string title, why;
    ObjectId thing = 0; // to show in the map. 0 for the whole match
    std::vector<Name> names;
    std::vector<std::vector<GraphNode>> chains; // each begins with an event
};
// Best first. An idea goes away once the script does something like it.
std::vector<ScriptIdea> script_ideas(const MapContent& map, const Graph& graph);
// Adds the nodes on the right of all others. Gives the events.
Result<std::vector<NodeId>> add_idea(Graph& graph, const ScriptIdea& idea);

} // namespace spline
