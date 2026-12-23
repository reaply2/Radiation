#pragma once
// Tracy zones. They compile to nothing unless SPLINE_TRACY is on, and the
// build system never turns it on for release builds.
#if defined(SPLINE_TRACY)
#include <tracy/Tracy.hpp>
#define SPLINE_ZONE(name) ZoneScopedN(name)
#else
#define SPLINE_ZONE(name) ((void)0)
#endif
