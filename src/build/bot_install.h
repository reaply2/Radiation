#pragma once
// Puts the waypoints, goals and script of a map where Omni-bot reads them.
#include "bots/bot_files.h"
#include "core/jobs.h"
#include "vfs/vfs.h"

namespace spline {

// The folder with the library of Omni-bot that belongs to the game, or an empty path.
std::filesystem::path installed_bots(const GameProfile& profile);

// Omni-bot has one folder for everything, inside of the game, and that must not
// change. So the first call copies it to `own_folder`. A folder that the
// profile names is used as it is. Returns the folder that the game must use.
Result<std::filesystem::path> install_bots(const BotData& data, const std::string& script, const std::string& name, const GameProfile& profile, int count, const std::filesystem::path& own_folder, Job* job = nullptr);

// How many bots join. Omni-bot reads it from its settings when a map starts
// (server_manager.gm), and forgets what the console says before that. Everything
// else in the file stays.
Status set_bot_count(const std::filesystem::path& folder, int count);

} // namespace spline
