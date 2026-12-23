#include "bench/runner.h"
#include "core/build_info.h"
#include "core/crash.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/generate.h"
#include "map/io.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace spline;
using json = nlohmann::json;

namespace {

constexpr const char* usage =
    "spline_bench [options] [benchmark ...]\n"
    "  --list                     show the benchmarks\n"
    "  --json <file>              also write the results to a file\n"
    "  --samples <n>              override the sample count\n"
    "  --check-budgets            fail when a result misses its target (release builds)\n"
    "  --compare <before> <after> compare two result files, fail when something is over 10% slower\n"
    "  --force                    compare results from different machines or builds\n"
    "  --write-map <S|M|L> <file> write a generated test map\n";

int fail(const std::string& message) {
    std::fprintf(stderr, "%s\n", message.c_str());
    return 2;
}

Result<json> load(const std::string& name) {
    auto text = read_file(path_from_utf8(name), 64 << 20);
    if (!text) return text.error();
    json parsed = json::parse(*text, nullptr, false);
    if (parsed.is_discarded()) return Error{ErrorCode::corrupt, "this is not a JSON file.", name, ""};
    return parsed;
}

int compare(const std::string& before_name, const std::string& after_name, bool force) {
    const auto before = load(before_name), after = load(after_name);
    if (!before) return fail(before.error().text());
    if (!after) return fail(after.error().text());
    const auto result = bench::compare(*before, *after, force);
    if (!result) return fail(result.error().text());
    for (const json& row : result->at("rows")) {
        std::printf("%-22s %9.3f ms -> %9.3f ms  %+6.1f%% %s\n", row.at("name").get<std::string>().c_str(), row.at("before_ms").get<double>(),
                    row.at("after_ms").get<double>(), row.at("change").get<double>() * 100, row.at("slower").get<bool>() ? "SLOWER" : "");
    }
    return result->at("slower").empty() ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    report_crashes_to_stderr();
    const std::vector<std::string> args = command_line_utf8(argc, argv);
    bench::RunOptions options;
    std::string json_file, before, after;
    bool check = false, force = false;
    for (std::size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        const std::size_t left = args.size() - i - 1;
        if (arg == "--list") {
            for (const auto& s : bench::scenarios()) std::printf("%-22s %s\n", s.name.c_str(), s.description.c_str());
            return 0;
        }
        if (arg == "--check-budgets") check = true;
        else if (arg == "--force") force = true;
        else if (arg == "--json" && left >= 1) json_file = args[++i];
        else if (arg == "--samples" && left >= 1) options.samples = std::atoi(args[++i].c_str());
        else if (arg == "--write-map" && left >= 2) {
            const char size = args[++i].empty() ? ' ' : args[i][0];
            if (size != 'S' && size != 'M' && size != 'L') return fail(usage);
            const auto saved = save_file(path_from_utf8(args[++i]), write_map(generate_test_map(test_map_size(size))), {.backups = 0});
            return saved ? 0 : fail(saved.error().text());
        }
        else if (arg == "--compare" && left >= 2) before = args[++i], after = args[++i];
        else if (!arg.starts_with("-")) options.names.push_back(arg);
        else return fail(usage);
    }
    if (!before.empty()) return compare(before, after, force);
    if (check && std::strcmp(build_info().type, "release") != 0) return fail("Targets apply to release builds only.");
    options.progress = [](std::size_t i, std::size_t count, const std::string& name) {
        std::fprintf(stderr, "[%zu/%zu] %s\n", i + 1, count, name.c_str());
        return true;
    };
    const auto result = bench::run(options);
    if (!result) return fail(result.error().text());
    std::printf("%s", bench::text_table(*result).c_str());
    if (!json_file.empty()) {
        const auto path = path_from_utf8(json_file);
        std::error_code ec;
        if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
        if (auto s = save_file(path, result->dump(2) + "\n", {.backups = 0}); !s) return fail(s.error().text());
    }
    return check && !bench::over_budget(*result).empty() ? 1 : 0;
}
