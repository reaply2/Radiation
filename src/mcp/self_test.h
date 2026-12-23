#pragma once
#include "core/jobs.h"
#include "mcp/schema.h"

#include <string>
#include <vector>

namespace spline::mcp {

struct SelfTest {
    std::string name;
    std::vector<std::string> covers; // tools, and edit operations as "edit:<name>"
};
const std::vector<SelfTest>& self_tests();

// Tools and edit operations that no self-test covers. Must be empty.
std::vector<std::string> uncovered();

// Runs the named tests, or all, in a temporary folder of their own.
json run_self_tests(const std::vector<std::string>& names, Job* job);

} // namespace spline::mcp
