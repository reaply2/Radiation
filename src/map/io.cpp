#include "map/io.h"

#include "core/platform.h"
#include "core/profile.h"

namespace spline {

Result<LoadedMap> load_map_file(const std::filesystem::path& path) {
    SPLINE_ZONE("load_map_file");
    auto text = read_file(path, max_map_file_size);
    if (!text) return text.error();
    const FileStamp stamp = stamp_of(*text);
    auto parsed = parse_map(std::move(*text), path_to_utf8(path));
    if (!parsed) return parsed.error();
    return LoadedMap{std::move(*parsed), stamp};
}

Result<FileStamp> save_map_file(const std::filesystem::path& path, const MapContent& map, const SaveMapOptions& options) {
    SPLINE_ZONE("save_map_file");
    const std::string text = write_map(map);
    if (options.verify) {
        std::string difference = "the text";
        const auto again = parse_map(text, path_to_utf8(path));
        if (!again || !same_meaning(map, again->map, &difference)) {
            return Error{ErrorCode::internal,
                         "the new file would not match the map (" + (again ? difference : again.error().text()) +
                             "), so nothing was saved.",
                         path_to_utf8(path), "Your old file is unchanged. Please report this as a bug."};
        }
    }
    if (auto s = save_file(path, text, options.file); !s) return s.error();
    return stamp_of(text);
}

} // namespace spline
