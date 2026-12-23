#pragma once
// Makes test maps in code, so tests and benchmarks need no game files.
#include "map/document.h"

namespace spline {

struct TestMapSpec {
    std::size_t brushes = 1000;
    std::size_t patches = 0;
    std::size_t entities = 50; // with the world
    std::uint64_t seed = 1;
};

// The sizes in PROMPT.md: 'S', 'M' and 'L'.
TestMapSpec test_map_size(char size);

// The same spec gives the same map on every platform.
MapContent generate_test_map(const TestMapSpec& spec);

} // namespace spline
