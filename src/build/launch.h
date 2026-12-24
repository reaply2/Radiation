#pragma once
// Puts a finished map where the game looks for it, and starts the game in it.
#include "core/process.h"
#include "map/document.h"
#include "vfs/vfs.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct LaunchOptions {
    // The game saves these settings for good, so by default its own stay as they are.
    enum class Screen { as_in_game, window, full };
    Screen screen = Screen::as_in_game;
    int width = 1600, height = 900;
    int team = 0;         // 0 lets the player choose, 1 Axis, 2 Allies
    int player_class = 0; // 0 soldier, 1 medic, 2 engineer, 3 field ops, 4 covert ops
    int bots = 0;
    bool watch_script = false; // the game prints what its script does, for the editor to show
    std::string arguments; // more, as one would type them
    friend bool operator==(const LaunchOptions&, const LaunchOptions&) = default;
};

// The folder that the game writes to. Maps go to etmain/maps in it. It is the
// profile's home folder, or else the one the game uses by itself, or else
// `own_folder`. Never the game's install, unless the profile says so.
std::filesystem::path output_folder(const GameProfile& profile, const std::filesystem::path& own_folder);

// Copies the map with what belongs to it: light pictures, its shader, and the
// script files beside the .map. Older files are kept as backups. Returns
// warnings, such as an archive that hides the new map.
Result<std::vector<std::string>> install_map(const std::filesystem::path& bsp, const std::string& name, const std::filesystem::path& source_map, const GameProfile& profile,
                                             const std::filesystem::path& output, const std::string* script = nullptr);

// The program and its arguments. `output` is the home folder of the game.
Result<ProcessOptions> launch_command(const GameProfile& profile, const std::string& name, const std::filesystem::path& output, const LaunchOptions& options);
// ET: Legacy runs this file when the map starts. It joins the chosen team.
Status write_join_file(const GameProfile& profile, const std::string& name, const std::filesystem::path& output, const LaunchOptions& options);

// A copy of the map in which both teams start at one place.
MapContent start_here(const MapContent& map, Vec3 eye, double yaw);

// Lines of the game's console log that say what is wrong with the map, each
// once and without colours. Input is hostile.
std::vector<std::string> game_errors(std::string_view log);

// Adds what the game cannot do without, to a copy. Returns what was added, for people.
std::vector<std::string> make_playable(MapContent& map, Vec3 eye, double yaw);

} // namespace spline
