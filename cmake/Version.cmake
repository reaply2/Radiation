# Runs on every build, so the commit in the version header is never stale.
execute_process(COMMAND git -C "${SOURCE_DIR}" rev-parse --short=12 HEAD
    OUTPUT_VARIABLE commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE failed)
if(failed)
    set(commit "unknown")
else()
    execute_process(COMMAND git -C "${SOURCE_DIR}" status --porcelain --untracked-files=no
        OUTPUT_VARIABLE dirty ERROR_QUIET)
    if(dirty)
        string(APPEND commit "-dirty")
    endif()
endif()
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT
"#pragma once
#define SPLINE_VERSION \"${VERSION}\"
#define SPLINE_COMMIT \"${commit}\"
")
