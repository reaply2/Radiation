#include "core/crash.h"
#include "fuzz/checks.h"

extern "C" int LLVMFuzzerInitialize(int*, char***) {
    spline::report_crashes_to_stderr();
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, std::size_t size) {
    spline::fuzz::check_map_text({reinterpret_cast<const char*>(data), size});
    return 0;
}
