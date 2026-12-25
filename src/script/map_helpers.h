#pragma once
// Some nodes need more than a script: an entity that shows text to one team, or
// a box that notices players. compile_graph lists them, and this puts them into
// the copy of the map that goes to the compiler. The map of the user stays as
// it is. See docs/adr/0010-script-graph.md.
#include "map/document.h"
#include "script/graph.h"

#include <optional>

namespace spline {

std::optional<Vec3> entity_middle(const Entity& entity); // of its brushes, or its origin
// The middle of the thing with this targetname or script name.
std::optional<Vec3> place_of(const MapContent& map, std::string_view name);
// Gives what went wrong, for people.
std::vector<std::string> add_map_helpers(MapContent& map, const CompiledGraph& script);

} // namespace spline
