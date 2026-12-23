#pragma once
// A big script graph to measure with, made of everything a graph can have.
#include "script/graph.h"

namespace spline::bench {

// The game has 10 numbers for each script name, and the graph keeps to that.
Graph test_graph(std::size_t nodes);

} // namespace spline::bench
