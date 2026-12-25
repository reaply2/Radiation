#pragma once
// Finding things in a script, giving one name another one in the map and in the
// script at once, and ready-made scripts that only ask for a few names.
#include "map/document.h"
#include "map/edit.h"
#include "script/graph.h"

namespace spline {

struct FoundNode {
    NodeId node = 0;
    std::string title, detail;
};
// All words must stand in the node: in its title, its name, its settings, its notes or its script name.
std::vector<FoundNode> find_nodes(const Graph& graph, const ScriptCatalogue& catalogue, std::string_view text, std::size_t most = 200);

struct NameUses {
    std::size_t map = 0, script = 0;  // how many values of things, and how many places in nodes
    bool named = false;               // something in the map really has this name
    bool any() const { return map + script > 0; }
};
// Targetnames and script names, the keys that lead to them, script blocks, and
// the name that players see on a spawn area.
NameUses count_name(const MapContent& map, const Graph& graph, const ScriptCatalogue& catalogue, std::string_view name);
// Why a name cannot become this one. Empty when it can.
std::string bad_new_name(const MapContent& map, const Graph& graph, const ScriptCatalogue& catalogue, std::string_view from, std::string_view to);
Result<NameUses> rename_everywhere(const MapDocument& document, MapEdit& edit, Graph& graph, const ScriptCatalogue& catalogue, const std::string& from, const std::string& to);

// ---- Ready-made scripts

struct ScriptRecipe {
    std::string id, title, text;
    std::vector<ScriptArg> asks;
};
const std::vector<ScriptRecipe>& script_recipes();
// Which question still needs an answer. Empty when all have one.
std::string recipe_problem(const ScriptRecipe& recipe, const std::vector<std::string>& answers);
// Adds it on the right of all other nodes. Gives the events.
Result<std::vector<NodeId>> add_recipe(Graph& graph, const ScriptRecipe& recipe, const std::vector<std::string>& answers);

} // namespace spline
