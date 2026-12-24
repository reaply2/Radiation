#include "build/bot_install.h"

#include "bots/bot_script.h"
#include "core/platform.h"

#include <algorithm>

namespace fs = std::filesystem;

namespace spline {
namespace {

bool has_library(const fs::path& folder) {
    std::error_code ec;
    for (const auto& f : fs::directory_iterator(folder, ec)) {
        const std::string name = path_to_utf8(f.path().filename());
        // InitOmnibot in g_etbot_interface.cpp and BotLoadLibrary.cpp: omnibot_et.dll, .so and the x64 ones
        if (name.starts_with("omnibot_et") && (name.ends_with(".dll") || name.ends_with(".so"))) return true;
    }
    return false;
}

// The libraries, by size and time. Another version of Omni-bot is copied again.
std::string mark_of(const fs::path& folder) {
    std::vector<std::string> lines;
    std::error_code ec;
    for (const auto& f : fs::directory_iterator(folder, ec)) {
        if (f.is_regular_file(ec)) lines.push_back(path_to_utf8(f.path().filename()) + " " + std::to_string(f.file_size(ec)) + " " + std::to_string(f.last_write_time(ec).time_since_epoch().count()));
    }
    std::sort(lines.begin(), lines.end());
    std::string out = path_to_utf8(folder) + "\n";
    for (const std::string& l : lines) out += l + "\n";
    return out;
}

} // namespace

fs::path installed_bots(const GameProfile& profile) {
    std::vector<fs::path> places;
    if (!profile.omnibot_path.empty()) return has_library(profile.omnibot_path) ? profile.omnibot_path : fs::path();
    if (!profile.mod.empty()) places.push_back(profile.base_path / path_from_utf8(profile.mod) / "omni-bot");
    places.push_back(profile.base_path / "legacy" / "omni-bot");
    places.push_back(profile.base_path / "omni-bot");
    for (const fs::path& p : places) {
        if (has_library(p)) return p;
    }
    return {};
}

Result<fs::path> install_bots(const BotData& data, const std::string& script, const std::string& name, const GameProfile& profile, int count, const fs::path& own_folder, Job* job) {
    const fs::path from = installed_bots(profile);
    if (from.empty()) return Error{ErrorCode::not_found, "Omni-bot was not found, so there are no bots.", path_to_utf8(profile.omnibot_path.empty() ? profile.base_path : profile.omnibot_path), "Choose its folder in the game settings. It contains omnibot_et."};
    fs::path to = from;
    std::error_code ec;
    // The game folder is never written to, so a folder in it is only copied from.
    const fs::path in_game = fs::weakly_canonical(from, ec).lexically_relative(fs::weakly_canonical(profile.base_path, ec));
    if (profile.omnibot_path.empty() || (!in_game.empty() && *in_game.begin() != "..")) {
        to = own_folder;
        const fs::path mark = to / "copied.txt";
        const std::string wanted = mark_of(from);
        const auto have = read_file(mark, 1 << 20);
        if (!have || *have != wanted) {
            std::vector<fs::path> files;
            for (fs::recursive_directory_iterator at(from, ec), end; !ec && at != end; at.increment(ec)) {
                if (at->is_regular_file(ec)) files.push_back(at->path());
            }
            if (ec) return Error{ErrorCode::access_denied, "Omni-bot cannot be copied: " + ec.message(), path_to_utf8(from), ""};
            for (std::size_t i = 0; i < files.size(); ++i) {
                if (job && job->cancel_requested()) return Error{ErrorCode::cancelled, "cancelled.", "", ""};
                if (job && i % 64 == 0) job->report(static_cast<float>(i) / static_cast<float>(files.size()), "Copying Omni-bot, only this time");
                const fs::path target = to / fs::relative(files[i], from, ec);
                fs::create_directories(target.parent_path(), ec);
                fs::copy_file(files[i], target, fs::copy_options::overwrite_existing, ec);
                if (ec) return Error{ErrorCode::access_denied, "Omni-bot cannot be copied: " + ec.message(), path_to_utf8(target), "Is the game still open? Is the drive full?"};
            }
            if (auto s = save_file(mark, wanted, {.backups = 0}); !s) return s.error();
        }
    }
    const fs::path nav = to / "et" / "nav";
    fs::create_directories(nav, ec);
    auto way = write_way(data.nav, data.nav.version == 9 ? 9 : 8);
    if (!way) return way.error();
    const std::pair<std::string, std::string> files[] = {{name + ".way", std::move(*way)}, {name + "_goals.gm", write_goals(data.goals)}, {name + ".gm", update_bot_script(script, data.plan)}};
    for (const auto& [file, text] : files) {
        const fs::path target = nav / path_from_utf8(file);
        const auto old = stamp_file(target, max_way_size);
        if (old && *old == stamp_of(text)) continue;
        if (auto s = save_file(target, text, {.backups = 5}); !s) return s.error();
    }
    if (auto s = set_bot_count(to, count); !s) return s.error();
    return to;
}

Status set_bot_count(const fs::path& folder, int count) {
    const fs::path file = folder / "et" / "user" / "omni-bot.cfg";
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::string text;
    if (fs::exists(file, ec)) {
        auto old = read_file(file, 1 << 20);
        if (!old) return old.error();
        text = std::move(*old);
    }
    const std::string number = std::to_string(count > 0 ? std::min(count, 63) : -1);
    std::string out;
    bool inside = false, found = false;
    const auto add = [&] { out += "MinBots = " + number + "\nMaxBots = " + number + "\n"; };
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        const std::string_view line = std::string_view(text).substr(at, end - at);
        at = end + 1;
        if (line.starts_with('[')) inside = line.starts_with("[ServerManager]");
        if (inside && (line.starts_with("MinBots") || line.starts_with("MaxBots"))) continue;
        out += std::string(line) + "\n";
        if (inside && line.starts_with('[')) found = true, add();
    }
    if (!found) out += "[ServerManager]\n", add();
    return out == text ? Status() : save_file(file, out, {.backups = 5});
}

} // namespace spline
