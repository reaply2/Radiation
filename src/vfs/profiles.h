#pragma once
// The list of game folders. The editor and spline-mcp read the same file.
#include "vfs/vfs.h"

#include <string>
#include <string_view>
#include <vector>

namespace spline {

Result<std::vector<GameProfile>> parse_profiles(std::string_view json, const std::string& where);
Result<std::vector<GameProfile>> read_profiles(const std::filesystem::path& file);
std::string write_profiles(const std::vector<GameProfile>& profiles);

struct FoundGame {
    GameProfile profile;
    std::string reason; // where it was found, such as "Program Files"
    Status status;      // of check_game_folder
};
// Looks in the usual places. Slow, so call it from a job. Usable ones come first.
std::vector<FoundGame> find_installed_games();
// Fills in what a folder tells about itself: which game, its program and home.
GameProfile profile_from_folder(const std::filesystem::path& folder);

// The folder that the game writes to when nobody says otherwise (Sys_DefaultHomePath).
// Empty when that is its own folder.
std::filesystem::path usual_home_folder(GameKind kind);

} // namespace spline
