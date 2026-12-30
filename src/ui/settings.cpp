#include "ui/settings.h"

#include "core/file_io.h"
#include "core/platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>

using json = nlohmann::json;
namespace fs = std::filesystem;

namespace spline {

const GameProfile* Settings::active() const {
    for (const GameProfile& p : profiles) {
        if (p.name == profile) return &p;
    }
    return profiles.empty() ? nullptr : &profiles.front();
}

void Settings::remember_map(const std::string& path) {
    std::erase(recent, path);
    recent.insert(recent.begin(), path);
    if (recent.size() > 12) recent.resize(12);
}

void Settings::remember_asset(const std::string& name) {
    std::erase(used_assets, name);
    used_assets.insert(used_assets.begin(), name);
    if (used_assets.size() > 48) used_assets.resize(48);
}

SettingsFiles write_settings(const Settings& s) {
    json presets = json::array();
    for (const CompilePreset& p : s.presets) presets.push_back({{"name", p.name}, {"bsp", p.bsp}, {"vis", p.vis}, {"light", p.light}});
    const LaunchOptions& l = s.play;
    const json play{{"screen", static_cast<int>(l.screen)}, {"width", l.width}, {"height", l.height}, {"team", l.team}, {"class", l.player_class}, {"bots", l.bots}, {"watch_script", l.watch_script}, {"arguments", l.arguments}};
    const auto spot = [](const Settings::Spot& p) { return json{{"name", p.name}, {"lon", p.lon}, {"lat", p.lat}, {"zoom", p.zoom}}; };
    json spots = json::array();
    for (const Settings::Spot& p : s.world_saved) spots.push_back(spot(p));
    const json out{{"version", 1}, {"profile", s.profile}, {"recent", s.recent}, {"favourites", s.favourites}, {"used_assets", s.used_assets}, {"asset_order", s.asset_order}, {"picture_size", s.picture_size}, {"lessons_done", s.lessons_done}, {"tags", s.tags}, {"shortcuts", s.shortcuts}, {"layout", s.layout}, {"picture_fit", s.picture_fit}, {"map_format", s.map_format},
                   {"window", {{"x", s.window.x}, {"y", s.window.y}, {"width", s.window.width}, {"height", s.window.height}, {"maximized", s.window.maximized}}},
                   {"view_mode", s.view_mode}, {"four_views", s.four_views}, {"grid", s.grid}, {"edges", s.edges}, {"tool_surfaces", s.tool_surfaces}, {"entities", s.entities},
                   {"animate", s.animate}, {"grid_size", s.grid_size}, {"fly_speed", s.fly_speed}, {"mouse_speed", s.mouse_speed}, {"text_size", s.text_size}, {"high_contrast", s.high_contrast}, {"safe_colors", s.safe_colors}, {"calm", s.calm}, {"brightness", s.brightness},
                   {"look_inside", s.look_inside}, {"show_bots", s.show_bots}, {"texture_lock", s.texture_lock}, {"autosave_minutes", s.autosave_minutes}, {"key_preset", s.key_preset}, {"script_view", s.script_view}, {"texture", s.texture}, {"solid_texture", s.solid_texture}, {"floor_texture", s.floor_texture},
                   {"ceiling_texture", s.ceiling_texture}, {"wall", s.wall}, {"step", s.step}, {"stairs_fit", s.stairs_fit}, {"stairs_railing", s.stairs_railing}, {"fence_ground", s.fence_ground}, {"fence_fit", s.fence_fit}, {"fence_random", s.fence_random}, {"fence_random_height", s.fence_random_height}, {"fence_random_width", s.fence_random_width}, {"fence_random_missing", s.fence_random_missing}, {"small_detail", s.small_detail}, {"spiral_degrees", s.spiral_degrees}, {"spiral_middle", s.spiral_middle}, {"spiral_pole", s.spiral_pole}, {"spiral_right", s.spiral_right}, {"room_height", s.room_height}, {"block_height", s.block_height}, {"blocker_height", s.blocker_height}, {"block_players", s.block_players}, {"block_bullets", s.block_bullets}, {"block_grenades", s.block_grenades}, {"sides", s.sides}, {"preset", s.preset}, {"presets", presets}, {"play", play}, {"allow_tools", s.allow_tools}, {"tools_launch", s.tools_launch},
                   {"world_saved", spots}, {"world_last", spot(s.world_last)}, {"world_random", s.world_random}};
    return {out.dump(2, ' ', false, json::error_handler_t::replace) + "\n", write_profiles(s.profiles)};
}

fs::path take_over_settings(const fs::path& folder, const fs::path& old_folder) {
    std::error_code ec;
    const fs::path mark = "settings.json"; // comes last, so a copy that was cut off starts again
    if (fs::exists(folder / mark, ec) || !fs::is_regular_file(old_folder / mark, ec)) return folder;
    const auto copy = [&](const fs::path& name) {
        fs::copy(old_folder / name, folder / name, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        return !ec;
    };
    for (fs::directory_iterator it(old_folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path name = it->path().filename();
        if (name == mark || name == "thumbnails" || name == "compile") continue; // those are made again
        if (!copy(name)) return old_folder;
    }
    return !ec && copy(mark) ? folder : old_folder;
}

Result<Settings> load_settings(const fs::path& folder) {
    Settings s;
    std::error_code ec;
    if (fs::exists(folder / "profiles.json", ec)) {
        auto profiles = read_profiles(folder / "profiles.json");
        if (!profiles) return profiles.error();
        s.profiles = std::move(*profiles);
    }
    const fs::path file = folder / "settings.json";
    if (!fs::exists(file, ec)) return s;
    const auto text = read_file(file, 16 << 20);
    if (!text) return text.error();
    const json in = json::parse(*text, nullptr, false, true);
    if (!in.is_object()) return Error{ErrorCode::corrupt, "the settings file is damaged.", path_to_utf8(file), "Rename it to start with fresh settings. An older copy is in the .spline-backup folder beside it."};
    // A value of the wrong type is ignored, so one typing mistake does not lose the rest.
    const auto get = [&](const char* key, auto& value) {
        const auto it = in.find(key);
        if (it == in.end()) return;
        try {
            it->get_to(value);
        } catch (const json::exception&) {
        }
    };
    get("profile", s.profile);
    get("recent", s.recent);
    get("lessons_done", s.lessons_done);
    get("favourites", s.favourites);
    get("used_assets", s.used_assets);
    if (s.used_assets.size() > 48) s.used_assets.resize(48);
    get("asset_order", s.asset_order);
    get("picture_size", s.picture_size);
    s.picture_size = std::clamp(s.picture_size, 48.0, 192.0);
    get("tags", s.tags);
    get("shortcuts", s.shortcuts);
    get("layout", s.layout);
    get("picture_fit", s.picture_fit);
    get("map_format", s.map_format);
    if (const auto w = in.find("window"); w != in.end() && w->is_object()) {
        const auto whole = [&](const char* key) {
            const auto it = w->find(key);
            return it != w->end() && it->is_number() ? static_cast<int>(std::clamp(it->get<double>(), -1e6, 1e6)) : 0;
        };
        s.window = {whole("x"), whole("y"), std::max(whole("width"), 0), std::max(whole("height"), 0), w->value("maximized", json()) == json(true)};
    }
    get("view_mode", s.view_mode);
    get("four_views", s.four_views);
    get("grid", s.grid);
    get("edges", s.edges);
    get("tool_surfaces", s.tool_surfaces);
    get("entities", s.entities);
    get("animate", s.animate);
    get("grid_size", s.grid_size);
    get("fly_speed", s.fly_speed);
    get("mouse_speed", s.mouse_speed);
    get("brightness", s.brightness);
    get("text_size", s.text_size);
    get("high_contrast", s.high_contrast);
    get("safe_colors", s.safe_colors);
    get("calm", s.calm);
    get("look_inside", s.look_inside);
    get("show_bots", s.show_bots);
    get("texture_lock", s.texture_lock);
    get("autosave_minutes", s.autosave_minutes);
    get("key_preset", s.key_preset);
    if (s.key_preset == "SplineEditor") s.key_preset = "Radiation"; // its old name
    get("script_view", s.script_view);
    get("texture", s.texture);
    get("floor_texture", s.floor_texture);
    get("solid_texture", s.solid_texture);
    get("ceiling_texture", s.ceiling_texture);
    get("wall", s.wall);
    get("step", s.step);
    get("stairs_fit", s.stairs_fit);
    get("stairs_railing", s.stairs_railing);
    get("fence_ground", s.fence_ground);
    get("fence_fit", s.fence_fit);
    get("fence_random", s.fence_random);
    get("fence_random_height", s.fence_random_height);
    get("fence_random_width", s.fence_random_width);
    get("fence_random_missing", s.fence_random_missing);
    s.fence_random_height = std::clamp(s.fence_random_height, 0.0, 24.0), s.fence_random_width = std::clamp(s.fence_random_width, 0.0, 60.0), s.fence_random_missing = std::clamp(s.fence_random_missing, 0.0, 60.0);
    get("small_detail", s.small_detail);
    get("spiral_degrees", s.spiral_degrees);
    get("spiral_middle", s.spiral_middle);
    get("spiral_pole", s.spiral_pole);
    get("spiral_right", s.spiral_right);
    s.spiral_degrees = std::clamp(s.spiral_degrees, 45.0, 3600.0), s.spiral_middle = std::clamp(s.spiral_middle, 0.0, 1024.0);
    get("room_height", s.room_height);
    get("block_height", s.block_height);
    get("blocker_height", s.blocker_height);
    s.blocker_height = std::clamp(s.blocker_height, 1.0, 4096.0);
    get("block_players", s.block_players);
    get("block_bullets", s.block_bullets);
    get("block_grenades", s.block_grenades);
    get("sides", s.sides);
    get("preset", s.preset);
    get("allow_tools", s.allow_tools);
    get("tools_launch", s.tools_launch);
    get("world_random", s.world_random);
    json spots = json::array(), last = json::object();
    get("world_saved", spots), get("world_last", last);
    const auto spot = [](const json& j, Settings::Spot& p) {
        try {
            p = {j.at("name"), j.at("lon"), j.at("lat"), j.value("zoom", 15.0)};
            return !p.name.empty() && std::abs(p.lon) <= 180 && std::abs(p.lat) <= 85 && p.zoom >= 0 && p.zoom <= 24;
        } catch (const json::exception&) { return false; }
    };
    for (const json& j : spots) if (Settings::Spot p; s.world_saved.size() < 200 && spot(j, p)) s.world_saved.push_back(std::move(p));
    if (Settings::Spot p; spot(last, p)) s.world_last = std::move(p);
    json presets = json::array(), play = json::object();
    get("presets", presets);
    get("play", play);
    try {
        for (const json& p : presets) s.presets.push_back({p.at("name"), p.value("bsp", "-meta"), p.value("vis", ""), p.value("light", "")});
        LaunchOptions& l = s.play;
        l.screen = static_cast<LaunchOptions::Screen>(std::clamp(play.value("screen", 0), 0, 2));
        l.width = std::clamp(play.value("width", l.width), 320, 16384);
        l.height = std::clamp(play.value("height", l.height), 240, 16384);
        l.team = std::clamp(play.value("team", l.team), 0, 2);
        l.player_class = std::clamp(play.value("class", l.player_class), 0, 4);
        l.bots = std::clamp(play.value("bots", l.bots), 0, 63);
        l.watch_script = play.value("watch_script", l.watch_script);
        l.arguments = play.value("arguments", l.arguments);
    } catch (const json::exception&) {
    }
    s.autosave_minutes = std::clamp(s.autosave_minutes, 0.0, 60.0);
    s.wall = std::clamp(s.wall, 1.0, 256.0);
    s.step = std::clamp(s.step, 1.0, 64.0);
    s.room_height = std::clamp(s.room_height, 8.0, 4096.0);
    s.block_height = std::clamp(s.block_height, 1.0, 4096.0);
    s.sides = std::clamp(s.sides, 3, 64);
    s.grid_size = std::clamp(s.grid_size, 0.125, 1024.0);
    s.fly_speed = std::clamp(s.fly_speed, 10.0, 20000.0);
    s.mouse_speed = std::clamp(s.mouse_speed, 0.05, 10.0);
    s.brightness = std::clamp(s.brightness, 0.5, 3.0);
    s.text_size = std::clamp(s.text_size, 8.0, 40.0);
    return s;
}

Status save_settings(const fs::path& folder, const SettingsFiles& files) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    for (const auto& [name, text] : {std::pair("settings.json", &files.settings), std::pair("profiles.json", &files.profiles)}) {
        if (const auto old = read_file(folder / name, 16 << 20); old && *old == *text) continue;
        if (auto saved = save_file(folder / name, *text, {.backups = 2}); !saved) return saved.error();
    }
    return {};
}

} // namespace spline
