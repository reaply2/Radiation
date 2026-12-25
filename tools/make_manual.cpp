// Makes the manual that comes with the editor:
//   spline_manual <docs/manual> <data/catalogue> <folder for the pages> [--check]
// With --check anything that is missing is a mistake.
#include "core/platform.h"
#include "script/manual.h"

#include <cstdio>
#include <string>

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "spline_manual <docs/manual> <data/catalogue> <folder for the pages> [--check]\n");
        return 2;
    }
    const auto manual = spline::make_manual(spline::path_from_utf8(argv[1]), spline::path_from_utf8(argv[2]));
    if (!manual) {
        std::fprintf(stderr, "%s\n", manual.error().text().c_str());
        return 1;
    }
    for (const std::string& p : manual->problems) std::fprintf(stderr, "%s\n", p.c_str());
    if (argc > 4 && std::string(argv[4]) == "--check" && !manual->problems.empty()) return 1;
    if (const auto s = spline::write_manual(*manual, spline::path_from_utf8(argv[1]), spline::path_from_utf8(argv[3])); !s) {
        std::fprintf(stderr, "%s\n", s.error().text().c_str());
        return 1;
    }
    std::printf("%zu pages, %zu pictures\n", manual->pages.size(), manual->pictures.size());
    return 0;
}
