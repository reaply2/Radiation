#pragma once

namespace spline {

struct BuildInfo {
    const char* version;
    const char* commit;
    const char* type;     // "release" or "debug"
    const char* compiler;
    const char* platform; // "windows" or "linux"
    const char* sanitizer; // empty when none
};

const BuildInfo& build_info();

} // namespace spline
