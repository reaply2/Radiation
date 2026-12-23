// Map scripts and the file with their graph.
#include "script_checks.h"

#include <cstddef>
#include <cstdint>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    if (size > 0 && text[0] == '{') {
        // A file that somebody damaged must not crash the compiler either.
        if (const auto file = spline::read_graph_file(text)) {
            const auto compiled = spline::compile_graph(file->graph, spline::fuzz::script_catalogue(), spline::GameKind::etlegacy);
            static_cast<void>(spline::check_graph(file->graph, compiled, {&spline::fuzz::script_catalogue(), spline::GameKind::etlegacy, nullptr, {}, {}, {}}));
        }
    }
    spline::fuzz::check_script_text(text);
    return 0;
}
