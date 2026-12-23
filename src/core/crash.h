#pragma once

namespace spline {

// Makes abort(), failed asserts and crashes write to stderr and end the
// process. Windows opens a dialog otherwise, and a program that nobody watches
// then waits for a click forever. Every program without a window calls this
// first in main().
void report_crashes_to_stderr();

} // namespace spline
