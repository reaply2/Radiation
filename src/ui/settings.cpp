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

SettingsFiles write_settings(const Settings& s) {
    const json out{{"version", 1}, {"profile", s.profile}, {"recent", s.recent}, {"favourites", s.favourites}, {"tags", s.tags}, {"shortcuts", s.shortcuts}, {"layout", s.layout},
                   {"view_mode", s.view_mode}, {"four_views", s.four_views}, {"grid", s.grid}, {"edges", s.edges}, {"tool_surfaces", s.tool_surfaces}, {"entities", s.entities},
                   {"animate", s.animate}, {"grid_size", s.grid_size}, {"fly_speed", s.fly_speed}, {"mouse_speed", s.mouse_speed}, {"text_size", s.text_size}, {"brightness", s.brightness}};
    return {out.dump(2, ' ', false, json::error_handler_t::replace) + "\n", write_profiles(s.profiles)};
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
    get("favourites", s.favourites);
    get("tags", s.tags);
    get("shortcuts", s.shortcuts);
    get("layout", s.layout);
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
