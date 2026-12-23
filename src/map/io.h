#pragma once
// Reading and writing .map files.
#include "core/file_io.h"
#include "core/result.h"
#include "map/document.h"

#include <string>
#include <vector>

namespace spline {

constexpr std::uint64_t max_map_file_size = 512ull << 20;

struct ParsedMap {
    MapContent map;
    std::vector<Diagnostic> diagnostics;
};

// Fails only when the braces or quotes do not match, because then nothing
// after that point can be trusted. A block it cannot understand is kept as a
// RawBlock and reported.
Result<ParsedMap> parse_map(std::string text, std::string_view file_name = {});

std::string write_map(const MapContent& map);

struct LoadedMap {
    ParsedMap parsed;
    FileStamp stamp;
};
Result<LoadedMap> load_map_file(const std::filesystem::path& path);

struct SaveMapOptions {
    SaveOptions file;
    // Reads the new text back and compares it before the old file is touched.
    bool verify = true;
};
Result<FileStamp> save_map_file(const std::filesystem::path& path, const MapContent& map, const SaveMapOptions& options = {});

} // namespace spline
