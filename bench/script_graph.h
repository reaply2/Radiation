#pragma once
// Big things to measure with: a script graph made of everything a graph can have, and waypoints.
#include "bots/way.h"
#include "script/graph.h"

namespace spline::bench {

// The game has 10 numbers for each script name, and the graph keeps to that.
Graph test_graph(std::size_t nodes);
// A square grid over an area, each point linked with its four neighbours.
NavMap test_waypoints(std::size_t count, const Aabb& area);

} // namespace spline::bench
