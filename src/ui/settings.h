#pragma once
// What the editor remembers between starts. It never blocks the window: the
// text is made here, and a job writes it.
#include "build/compile.h"
#include "build/launch.h"
#include "core/result.h"
#include "vfs/profiles.h"

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace spline {

struct WindowPlace {
    int x = 0, y = 0, width = 0, height = 0; // of its contents. No width before the first time
    bool maximized = false;
    friend bool operator==(const WindowPlace&, const WindowPlace&) = default;
};

struct Settings {
    std::vector<GameProfile> profiles; // in their own file, shared with spline-mcp
    std::string profile;               // name of the active one
    std::vector<std::string> recent;   // maps, newest first
    std::set<std::string> favourites;  // asset names
    std::vector<std::string> used_assets; // lately, newest first
    std::string asset_order = "kind";  // or "folder", or "name"
    double picture_size = 96;          // in the asset browser
    std::set<std::string> lessons_done; // their ids
    std::map<std::string, std::string> tags; // asset name to words
    std::map<std::string, std::string> shortcuts; // action id to keys, only changed ones
    WindowPlace window;                // of the whole program on the screen
    std::string map_format = "classic"; // of new maps, or "valve220"
    std::string picture_fit = "cut";   // of an imported loading picture, or "whole", or "stretch"
    std::string layout;                // of the panels, in Dear ImGui's own format
    std::string view_mode = "textured";
    bool four_views = false, grid = true, edges = false, tool_surfaces = true, entities = true, animate = false;
    double grid_size = 8;
    double fly_speed = 640; // units per second
    double mouse_speed = 1;
    double text_size = 15;
    bool high_contrast = false, safe_colors = false, calm = false; // see Look in theme.h
    double brightness = 1.4; // of the 3D view
    bool look_inside = true;  // caulk is not drawn, so that one sees into rooms
    bool show_bots = false;   // waypoints also while another tool is active
    bool texture_lock = true; // textures move along with brushes
    double autosave_minutes = 1; // 0 turns it off
    std::string key_preset = "Radiation";
    std::string script_view = "nodes"; // or "text", or "both"
    // The texture to paint with, and those of new rooms. Without "textures/".
    std::string solid_texture = "egypt_walls_sd/stucco03"; // the last one chosen that can be seen on a block
    std::string texture = "egypt_walls_sd/stucco03", floor_texture = "egypt_floor_sd/floor_c06", ceiling_texture = "egypt_walls_sd/stucco02";
    double wall = 16, step = 16, room_height = 192, block_height = 128;
    double blocker_height = 128; // of invisible blocks
    bool stairs_fit = true;      // new stairs make new steps when they are scaled
    bool stairs_railing = false; // and get posts and a handrail
    bool fence_ground = true, fence_fit = true, fence_random = false;
    double fence_random_height = 4, fence_random_width = 25, fence_random_missing = 8;
    bool small_detail = true;    // small blocks count as detail when a map is compiled
    double spiral_degrees = 360, spiral_middle = 32;
    bool spiral_pole = true, spiral_right = false;
    bool block_players = true, block_bullets = false, block_grenades = false;
    int sides = 16;
    std::string preset = "Quick look";   // for compiling
    std::vector<CompilePreset> presets;  // the user's own
    LaunchOptions play;
    struct Spot { std::string name; double lon = 0, lat = 0, zoom = 15; };
    std::vector<Spot> world_saved;       // places in the World tab
    Spot world_last;                     // no name before the first time
    bool world_random = true;            // it opens at another place each time
    bool allow_tools = false;  // AI assistants may connect over MCP
    bool tools_launch = false; // and may start the game

    const GameProfile* active() const;
    void remember_map(const std::string& path);
    void remember_asset(const std::string& name);
};

struct SettingsFiles {
    std::string settings, profiles; // contents
};
SettingsFiles write_settings(const Settings& settings);
// Missing files give the defaults. A damaged one is an error, and is kept.
Result<Settings> load_settings(const std::filesystem::path& folder);
// The editor was called SplineEditor once. Copies what it kept into the empty
// folder of the new name, and says which folder to use. The old one stays.
std::filesystem::path take_over_settings(const std::filesystem::path& folder, const std::filesystem::path& old_folder);
Status save_settings(const std::filesystem::path& folder, const SettingsFiles& files);

} // namespace spline
