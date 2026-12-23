#include "core/crash.h"

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdlib>

int main(int argc, char** argv) {
    spline::report_crashes_to_stderr();
    return Catch::Session().run(argc, argv);
}

// Hidden: these end the process on purpose. CTest runs each one with a short
// timeout, which fails if a dialog opens instead.
TEST_CASE("Crash: abort", "[.][crash]") { std::abort(); }
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
TEST_CASE("Crash: assert", "[.][crash]") { _ASSERTE(!"on purpose"); std::abort(); }
#endif
