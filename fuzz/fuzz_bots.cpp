// Waypoint, goal and script files of Omni-bot.
#include "bot_checks.h"

#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    spline::fuzz::check_bot_file({reinterpret_cast<const char*>(data), size});
    return 0;
}
