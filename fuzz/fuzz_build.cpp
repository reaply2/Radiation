// The output of the compiler and the files it leaves behind.
#include "build/compile.h"
#include "build/launch.h"
#include "build/package.h"
#include "map/bsp.h"
#include "map/sky.h"
#include "script/script.h"
#include "script/trace.h"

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
    if (const auto map = parse_bsp(text)) {
        static_cast<void>(map->cluster_at({1, 2, 3}));
        static_cast<void>(map->light_at({1, 2, 3}));
        for (const int cluster : {-1, 0, 1}) static_cast<void>(map->visible_indices(cluster));
    }
    static_cast<void>(change_sky(text, read_sky("a", text).light));
    static_cast<void>(parse_portals(text));
    static_cast<void>(parse_arena(text));
    static_cast<void>(playable_arena(text));
    ScriptTrace trace(parse_script(text.substr(0, size / 2)).script);
    static_cast<void>(trace.add(text.substr(size / 2)));
    return 0;
}
