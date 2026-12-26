#include "build/launch.h"

#include "build/package.h"
#include "script/script.h"

#include "map/check.h"
#include "map/sky_flight.h"

#include "build/compile.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "vfs/import.h"
#include "vfs/profiles.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace fs = std::filesystem;

namespace spline {
namespace {

bool same_folder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::equivalent(a, b, ec) && !ec) return true;
    const std::string x = path_to_utf8(fs::weakly_canonical(a, ec)), y = path_to_utf8(fs::weakly_canonical(b, ec));
#if defined(_WIN32)
    return iequals(x, y);
#else
    return x == y;
#endif
}

// Copies a file when it is different. The one that was there becomes a backup.
Status copy_changed(const fs::path& from, const fs::path& to, int backups) {
    if (same_folder(from, to)) return {};
    auto data = read_file(from, 512ull << 20);
    if (!data) return data.error();
    if (const auto old = stamp_file(to, 512ull << 20); old && *old == stamp_of(*data)) return {};
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    return save_file(to, *data, {.backups = backups});
}

constexpr const char* join_mark = "// Written by Radiation. It is replaced each time you press Play.\n";
constexpr const char* old_join_mark = "// Written by SplineEditor. ";

void set_key(Entity& entity, const char* key, const std::string& value) {
    std::erase_if(entity.keys, [&](const KeyValue& kv) { return iequals(kv.key, key); });
    KeyValue kv;
    kv.key = key;
    kv.value = value;
    entity.keys.push_back(std::move(kv));
}

Entity point_entity(MapContent& map, const char* classname, std::initializer_list<std::pair<const char*, std::string>> keys) {
    Entity entity;
    entity.id = map.next_id++;
    set_key(entity, "classname", classname);
    for (const auto& [key, value] : keys) set_key(entity, key, value);
    return entity;
}

} // namespace

fs::path output_folder(const GameProfile& profile, const fs::path& own_folder) {
    if (!profile.home_path.empty()) return profile.home_path;
    if (const fs::path usual = usual_home_folder(profile.kind); !usual.empty()) return usual;
    return own_folder;
}

Result<std::vector<std::string>> install_map(const fs::path& bsp, const std::string& name, const fs::path& source_map, const GameProfile& profile, const fs::path& output, const std::string* script) {
    const fs::path maps = output / "etmain" / "maps", work = bsp.parent_path();
    std::error_code ec;
    fs::create_directories(maps, ec);
    if (ec) return Error{ErrorCode::access_denied, "the folder for maps cannot be made: " + ec.message(), path_to_utf8(maps), "Choose another home folder in the game settings."};
    if (auto status = copy_changed(bsp, maps / (name + ".bsp"), 1); !status) return status.error();
    std::vector<std::string> warnings;
    // How high the sky is. With one beside the map file, that one is used.
    const std::string heights = name + "_tracemap.tga";
    if (const fs::path own = source_map.empty() ? fs::path() : source_map.parent_path() / (path_to_utf8(source_map.stem()) + "_tracemap.tga"); !own.empty() && fs::is_regular_file(own, ec)) {
        if (auto status = copy_changed(own, maps / heights, 1); !status) return status.error();
    } else if (const auto data = read_file(bsp, 512ull << 20)) {
        if (const auto seen = read_sky_heights(*data)) {
            const std::string picture = write_tracemap(*seen);
            if (const auto old = read_file(maps / heights, 1 << 20); !old || *old != picture) {
                if (auto status = save_file(maps / heights, picture, {.backups = 1}); !status) return status.error();
            }
            if (seen->covered * 50 > seen->open && profile.kind == GameKind::etlegacy) {
                char place[96];
                std::snprintf(place, sizeof place, "%.0f %.0f %.0f", seen->cover.x, seen->cover.y, seen->cover.z);
                warnings.push_back("Something solid is above the sky, for example at " + std::string(place) + ". Mortar shells that fly there vanish in ET: Legacy. Delete what is above the sky, or make the sky the highest thing there.");
            }
        } else if (seen.error().code != ErrorCode::corrupt) warnings.push_back("Mortars may lose their shells at the sky: " + seen.error().text());
    }
    // Light that does not fit into the map is beside it.
    for (fs::directory_iterator at(work / name, ec), end; !ec && at != end; at.increment(ec)) {
        std::error_code own;
        if (!at->is_regular_file(own)) continue;
        if (auto status = copy_changed(at->path(), maps / name / at->path().filename(), 0); !status) return status.error();
    }
    for (const std::string& shader : {"q3map2_" + name + ".shader", "spline_" + name + ".shader"}) {
        if (!fs::is_regular_file(work.parent_path() / "scripts" / shader, ec)) continue;
        if (auto status = copy_changed(work.parent_path() / "scripts" / shader, output / "etmain" / "scripts" / shader, 0); !status) return status.error();
    }
    if (!profile.imported.empty()) {
        if (auto status = write_imported_pk3(profile.imported, output / "etmain"); !status) warnings.push_back(status.error().text());
    }
    // Text files that the game reads for this map (g_script.c, cg_loadpanel.c, g_sv_entities.c).
    if (!source_map.empty()) {
        for (const char* ending : {".script", "_lms.script", ".objdata", "_lms.objdata", ".stats"}) {
            const fs::path from = source_map.parent_path() / (path_to_utf8(source_map.stem()) + ending);
            if (!fs::is_regular_file(from, ec) || (script && std::string_view(ending) == ".script")) continue;
            if (auto status = copy_changed(from, maps / (name + ending), 5); !status) return status.error();
        }
    }
    if (script) {
        const fs::path to = maps / (name + ".script");
        const auto old = read_file(to, max_script_size);
        if (!old || *old != *script) {
            if (auto status = save_file(to, *script, {.backups = 5}); !status) return status.error();
        }
    }
    // The game looks for the texts of its loading screen here, and complains
    // when there is no such file (CG_LoadArenaInfo in cg_missionbriefing.c).
    const fs::path arena = output / "etmain" / "scripts" / (name + ".arena");
    const fs::path own_arena = source_map.empty() ? fs::path() : source_map.parent_path() / (path_to_utf8(source_map.stem()) + ".arena");
    const bool has_own = !own_arena.empty() && fs::is_regular_file(own_arena, ec);
    GameProfile seen = profile;
    seen.home_path = output;
    seen.extra_folders.clear();
    seen.imported.clear();
    if (const auto files = Vfs::mount(seen)) {
        if (has_own || !(*files)->contains("scripts/" + name + ".arena")) {
            std::string text = "{\n\tmap \"" + name + "\"\n\tlongname \"" + name + "\"\n\ttype \"wolfmp wolfsw wolflms\"\n\ttimelimit 20\n\taxisRespawnTime 30\n\talliedRespawnTime 20\n\tbriefing \"\"\n\tlmsbriefing \"\"\n\taxiswintext \"\"\n\talliedwintext \"\"\n}\n";
            // The copy for Play here has another name, and the game compares it.
            if (has_own) {
                const auto own = read_file(own_arena, 1 << 20);
                if (!own) return own.error();
                text = *own;
                const std::string before = path_to_utf8(source_map.stem());
                if (const std::size_t at = text.find('"' + before + '"'); before != name && at != std::string::npos) text.replace(at + 1, before.size(), name);
                text = playable_arena(text);
            }
            fs::create_directories(arena.parent_path(), ec);
            const auto old = read_file(arena, 1 << 20);
            if (!old || *old != text) {
                if (auto status = save_file(arena, text, {.backups = 1}); !status) return status.error();
            }
        }
        // It also looks for sounds of the map, and says so when there are none
        // (CG_SoundLoadSoundFiles in cg_sound.c). A file with only a comment is fine.
        if (const std::string sounds = "sound/scripts/" + name + ".sounds"; !(*files)->contains(sounds)) {
            const fs::path to = output / "etmain" / "sound" / "scripts" / (name + ".sounds");
            fs::create_directories(to.parent_path(), ec);
            if (auto status = save_file(to, "// Sounds that the script of this map can play by name.\n", {.backups = 0}); !status) return status.error();
        }
        for (const char* ending : {".bsp", ".script"}) {
            const fs::path ours = maps / (name + ending);
            const auto found = (*files)->find_all("maps/" + name + ending);
            if (found.empty() || !fs::exists(ours, ec)) continue;
            const AssetSource& source = (*files)->sources()[found[0].source];
            if (source.type != AssetSource::Type::folder || !same_folder(source.path, output / "etmain")) {
                warnings.push_back("The game will load an older maps/" + name + ending + " from " + path_to_utf8(source.path) + ". Move that file away, or save your map with another name.");
            }
        }
    }
    return warnings;
}

Result<ProcessOptions> launch_command(const GameProfile& profile, const std::string& name, const fs::path& output, const LaunchOptions& options) {
    std::error_code ec;
    if (profile.executable.empty() || !fs::is_regular_file(profile.executable, ec)) {
        return Error{ErrorCode::not_found, "the program of the game was not found.", path_to_utf8(profile.executable), "Choose it in the game settings, such as etl.exe or ET.exe."};
    }
    if (profile.kind == GameKind::etlegacy && same_folder(output, profile.base_path)) {
        // FS_Startup in files.c ends the game with this.
        return Error{ErrorCode::invalid_argument, "ET: Legacy does not start when its home folder is the game folder itself.", path_to_utf8(output), "Choose another home folder in the game settings."};
    }
    ProcessOptions command;
    command.program = profile.executable;
    command.folder = profile.base_path;
    command.hidden = false;
    auto& a = command.arguments;
    const auto set = [&](const char* key, const std::string& value) { a.insert(a.end(), {"+set", key, value}); };
    set("fs_basepath", path_to_utf8(profile.base_path));
    set("fs_homepath", path_to_utf8(output));
    if (!profile.mod.empty() && !iequals(profile.mod, "etmain")) set("fs_game", profile.mod);
    set("sv_pure", "0"); // a loose map cannot be loaded otherwise
    set("logfile", "2"); // etconsole.log, for its errors
    if (options.watch_script) set("g_scriptDebug", "1");
    if (options.screen != LaunchOptions::Screen::as_in_game) set("r_fullscreen", options.screen == LaunchOptions::Screen::full ? "1" : "0");
    if (options.screen == LaunchOptions::Screen::window) {
        set("r_mode", "-1");
        set("r_customwidth", std::to_string(std::clamp(options.width, 320, 16384)));
        set("r_customheight", std::to_string(std::clamp(options.height, 240, 16384)));
    }
    if (options.bots > 0) {
        set("omnibot_enable", "1");
        if (!profile.omnibot_path.empty()) set("omnibot_path", path_to_utf8(profile.omnibot_path));
    }
    for (std::string& word : split_options(options.arguments)) a.push_back(std::move(word));
    a.insert(a.end(), {"+devmap", name});
    // Not "+bot minbots" here: the bots are not loaded yet then, and the server of
    // ET: Legacy 2.83.2 crashed with it. set_bot_count writes the number instead.
    return command;
}

Status write_join_file(const GameProfile& profile, const std::string& name, const fs::path& output, const LaunchOptions& options) {
    if (profile.kind != GameKind::etlegacy) return {}; // the original has no file for this
    // CG_MapAutoexec in cg_main.c. The command is "team <r|b> <class>" (Cmd_Team_f in g_cmds.c).
    const fs::path file = output / (profile.mod.empty() ? "etmain" : profile.mod) / ("autoexec_devmap_" + name + ".cfg");
    const auto old = read_file(file, 1 << 20);
    if (old && !old->starts_with(join_mark) && !old->starts_with(old_join_mark)) return {}; // the player's own
    std::error_code ec;
    if (options.team != 1 && options.team != 2) {
        if (old) fs::remove(file, ec);
        return {};
    }
    fs::create_directories(file.parent_path(), ec);
    return save_file(file, std::string(join_mark) + "team " + (options.team == 1 ? "r " : "b ") + std::to_string(std::clamp(options.player_class, 0, 4)) + "\n", {.backups = 0});
}

std::vector<std::string> game_errors(std::string_view log) {
    std::vector<std::string> found;
    while (!log.empty() && found.size() < 20) {
        const std::size_t end = std::min(log.find('\n'), log.size());
        const std::string_view raw = log.substr(0, std::min<std::size_t>(end, 1000));
        log.remove_prefix(std::min(end + 1, log.size()));
        std::string line;
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '^' && i + 1 < raw.size()) ++i; // a colour, such as ^1
            else if (static_cast<unsigned char>(raw[i]) >= ' ') line += raw[i];
        }
        // ET: Legacy puts the time before each line.
        line.erase(0, std::min(line.find_first_not_of(" 0123456789"), line.size()));
        const auto has = [&](const char* text) { return line.find(text) != std::string::npos; };
        if (!line.starts_with("ERROR") && !has("Error: ") && !has("G_Script") && !has("Couldn't load") && !has("No spawnpoints") && !has("Received signal")) continue;
        // Every map has these until it gets a script and a command map.
        if (has("No 'script_multiplayer' found") || has("No tracemap found")) continue;
        if (std::find(found.begin(), found.end(), line) == found.end()) found.push_back(std::move(line));
    }
    return found;
}

std::vector<std::string> make_playable(MapContent& map, Vec3 eye, double yaw) {
    std::vector<std::string> notes;
    bool any_objective = false;
    std::optional<std::string> spot;
    for (const Entity& e : map.entities) {
        any_objective |= iequals(e.classname(), "team_WOLF_objective");
        const std::string* origin = e.find("origin");
        const std::string* flags = e.find("spawnflags");
        // SelectRandomTeamSpawnPoint in g_team.c skips points without flag 2.
        if (origin && flags && (std::atoi(flags->c_str()) & 2) && (iequals(e.classname(), "team_CTF_redspawn") || iequals(e.classname(), "team_CTF_bluespawn"))) spot = *origin;
    }
    if (!spot) {
        map = start_here(map, eye, yaw);
        spot = *map.entities.back().find("origin");
        notes.push_back("The map has no active spawn point, so you start at the camera. Place spawn points with the buttons on the left.");
    }
    if (!any_objective) {
        // Without one the game stops with "No spawnpoints found" when a player joins.
        map.entities.push_back(point_entity(map, "team_WOLF_objective", {{"origin", *spot}, {"description", "Start"}}));
        map.renumber = true;
        notes.push_back("The map has no spawn area, which the game needs. One was added to the test copy. Problems has a button that adds it to your map.");
    }
    if (!has_view(map)) {
        Vec3 at;
        std::sscanf(spot->c_str(), "%lf %lf %lf", &at.x, &at.y, &at.z);
        char origin[96];
        std::snprintf(origin, sizeof origin, "%.6g %.6g %.6g", at.x, at.y, at.z + 40);
        map.entities.push_back(point_entity(map, "info_player_intermission", {{"origin", origin}, {"spawnflags", "3"}}));
        map.renumber = true;
        notes.push_back("The map has no view for spectators, which the game needs. One was added to the test copy. Problems has a button that adds it to your map.");
    }
    return notes;
}

MapContent start_here(const MapContent& map, Vec3 eye, double yaw) {
    MapContent copy = map;
    // The other spawns stay, because the script may name them, but they are off.
    for (Entity& e : copy.entities) {
        if (iequals(e.classname(), "team_CTF_redspawn") || iequals(e.classname(), "team_CTF_bluespawn")) set_key(e, "spawnflags", "0");
    }
    char origin[96], angle[32];
    // The view of a player is 40 above the middle of the box, and the box starts 24 below it (bg_public.h).
    std::snprintf(origin, sizeof origin, "%.0f %.0f %.0f", std::round(eye.x), std::round(eye.y), std::round(eye.z - 40));
    std::snprintf(angle, sizeof angle, "%.0f", std::round(yaw));
    for (const char* name : {"team_CTF_redspawn", "team_CTF_bluespawn"}) copy.entities.push_back(point_entity(copy, name, {{"origin", origin}, {"angle", angle}, {"spawnflags", "2"}}));
    copy.renumber = true;
    return copy;
}

} // namespace spline
