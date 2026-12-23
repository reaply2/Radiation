#pragma once
// What we measure. Each scenario matches a line in the performance targets of
// PROMPT.md, or watches a cost that could grow unnoticed.
#include <functional>
#include <string>
#include <vector>

namespace spline::bench {

struct Scenario {
    std::string name;
    std::string description;
    double budget_ms = 0; // for the 99th percentile in a release build. 0 when there is no target.
    int samples = 30;
    // Builds the input, which is not timed, and returns a function that does
    // the work once and gives the time in milliseconds.
    std::function<std::function<double()>()> prepare;
};

const std::vector<Scenario>& scenarios();

} // namespace spline::bench
