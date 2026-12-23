#pragma once
// Which textures, models and sounds belong to each compiled map in the game files.
#include "vfs/shader_index.h"
#include "vfs/vfs.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace spline {

class Job;

// The names in a compiled map: its surfaces, and everything in its entities
// that looks like a file. Input is hostile.
Result<std::vector<std::string>> read_bsp_names(std::string_view data);

// Words of a map script, a sound script or entity text that name a file or a
// sound script. In lower case, without the ending.
std::vector<std::string> file_words(std::string_view text);

struct MapSet {
    std::string name;                      // of the map, such as "goldrush"
    std::unordered_set<std::string> names; // asset_stem() of everything in it
};

// Lower case and without the ending, because maps say .tga for a .jpg.
std::string asset_stem(std::string_view name);

// Reads all maps, sorted by name. A model that was built into a map leaves no
// name there, so it counts when the map has all of its skins. An archive with
// one map belongs to this map with all that is in it. The cache keeps what was
// read from the large files. It may be empty.
std::vector<MapSet> find_map_sets(const Vfs& vfs, const ShaderIndex& shaders, const std::filesystem::path& cache, Job* job = nullptr);

} // namespace spline
