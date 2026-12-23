#include "core/crash.h"
#include "core/platform.h"

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <thread>

std::filesystem::path test_program;

int main(int argc, char** argv) {
    // Tests start this program again, as a child that is easy to look at.
    if (argc > 1 && std::string_view(argv[1]) == "--child") {
        const auto words = spline::command_line_utf8(argc, argv);
        for (std::size_t i = 2; i < words.size(); ++i) std::printf("[%s]\n", words[i].c_str());
        std::fflush(stdout);
        if (words.size() > 2 && words[2] == "sleep") std::this_thread::sleep_for(std::chrono::seconds(60));
        return 7;
    }
    test_program = std::filesystem::absolute(spline::path_from_utf8(spline::command_line_utf8(argc, argv).at(0)));
#if defined(_WIN32)
    if (!test_program.has_extension()) test_program += ".exe";
#endif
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
