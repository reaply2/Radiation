#include "core/crash.h"
#include "fuzz/checks.h"

#include <random>

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    spline::report_crashes_to_stderr();
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, std::size_t size) {
    // One file per process, so several fuzzers can run at once.
    static const auto path = std::filesystem::temp_directory_path() / ("spline_fuzz_" + std::to_string(std::random_device{}()) + ".pk3");
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    spline::fuzz::check_pk3_file(path);
    return 0;
}
