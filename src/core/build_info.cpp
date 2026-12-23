#include "core/build_info.h"

#include "spline_version.h"

#define SPLINE_STR2(x) #x
#define SPLINE_STR(x) SPLINE_STR2(x)

namespace spline {

const BuildInfo& build_info() {
    static const BuildInfo info{
        SPLINE_VERSION,
        SPLINE_COMMIT,
#if defined(NDEBUG)
        "release",
#else
        "debug",
#endif
#if defined(__clang__)
        "clang " __clang_version__,
#elif defined(__GNUC__)
        "gcc " __VERSION__,
#elif defined(_MSC_FULL_VER)
        "msvc " SPLINE_STR(_MSC_FULL_VER),
#else
        "unknown",
#endif
#if defined(_WIN32)
        "windows",
#else
        "linux",
#endif
#if defined(__SANITIZE_ADDRESS__)
        "address",
#elif defined(__SANITIZE_THREAD__)
        "thread",
#else
        "",
#endif
    };
    return info;
}

} // namespace spline
