#pragma once
#include "bench/scenarios.h"
#include "core/result.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <optional>

namespace spline::bench {

struct RunOptions {
    std::vector<std::string> names; // empty runs all of them
    int samples = 0;                // 0 uses the number of each scenario
    const std::vector<Scenario>* scenarios = nullptr; // the ones without a window when null
    std::string driver = "none, headless";
    // Called before each scenario with its index, the total and its name.
    // Return false to stop.
    std::function<bool(std::size_t, std::size_t, const std::string&)> progress;
};

// Only one run can be active at a time. A second one fails.
Result<nlohmann::json> run(const RunOptions& options);

// Names of the results that miss their target.
std::vector<std::string> over_budget(const nlohmann::json& run);

// Compares two results of run(). Fails when they come from different machines
// or builds, unless forced. The change is that of the median.
Result<nlohmann::json> compare(const nlohmann::json& before, const nlohmann::json& after, bool force);
constexpr double slower_limit = 0.10; // AGENTS.md blocks a change above this

std::string text_table(const nlohmann::json& run);

// Nearest-rank percentile of sorted values.
double percentile(const std::vector<double>& sorted, double p);

} // namespace spline::bench
