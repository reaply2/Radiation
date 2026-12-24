#pragma once
// Puts a finished map with everything it needs into one pk3, and leaves out
// what every player has already.
#include "core/jobs.h"
#include "vfs/vfs.h"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace spline {

// scripts/<map>.arena: what the menus and the loading screen say about a map.
// Keys that this program does not know stay.
struct ArenaInfo {
    std::vector<std::pair<std::string, std::string>> keys;
    std::string get(std::string_view key) const;
    void set(std::string_view key, std::string value);
    friend bool operator==(const ArenaInfo&, const ArenaInfo&) = default;
};
ArenaInfo new_arena(const std::string& map); // with every key the game asks for
Result<ArenaInfo> parse_arena(std::string_view text); // the first map in it
std::string write_arena(const ArenaInfo& arena);
// The same text with its numbers written as the game reads them. A quoted number makes it drop the whole map from its list.
std::string playable_arena(std::string_view text);

// Shaders that the game asks for by name to draw a command map (cg_main.c).
std::string command_map_shader(const std::string& map);

struct PackageRequest {
    std::string name; // of the map in the game
    std::filesystem::path source_map; // files beside it belong to it
    std::filesystem::path home;       // where the finished map was put
    GameProfile profile;
    std::filesystem::path to;         // the new pk3
};
struct PackageResult {
    std::vector<std::string> files;   // in the pk3
    std::vector<std::string> missing; // the map asks for these, and nobody has them
    std::vector<std::string> notes;   // what is worth knowing, or still to do
    std::uint64_t size = 0;
};
Result<PackageResult> make_package(const PackageRequest& request, Job* job = nullptr);

// Is this an archive that comes with the game?
bool is_stock_archive(const std::filesystem::path& pk3);

} // namespace spline
