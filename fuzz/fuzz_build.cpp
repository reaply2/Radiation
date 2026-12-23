// The output of the compiler and the files it leaves behind.
#include "build/compile.h"
#include "build/launch.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace spline;
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    CompileLog log;
    log.add(text.substr(0, size / 2));
    log.add(text.substr(size / 2));
    log.finish();
    if (log.progress() < 0 || log.progress() > 1) {
        std::fprintf(stderr, "progress is %f\n", static_cast<double>(log.progress()));
        std::abort();
    }
    auto items = log.items();
    locate(items, MapContent{});
    static_cast<void>(read_leak_line(text));
    static_cast<void>(open_place(text, {1, 2, 3}));
    static_cast<void>(split_options(text));
    static_cast<void>(game_errors(text));
    return 0;
}
