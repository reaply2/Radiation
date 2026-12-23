#include "core/crash.h"

#if defined(_WIN32)
#include <windows.h>
// windows.h must come first.
#include <crtdbg.h>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#endif

namespace spline {

void report_crashes_to_stderr() {
#if defined(_WIN32)
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    _set_error_mode(_OUT_TO_STDERR);
#if defined(_MSC_VER)
    _set_abort_behavior(_WRITE_ABORT_MSG, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#if defined(_DEBUG)
    for (const int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
#endif
#endif
#endif
}

} // namespace spline
