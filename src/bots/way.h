#pragma once
// Omni-bot waypoints: what they are, and the files that hold them. The formats
// were read from Omni-bot 0.83 (PathPlannerWaypoint.cpp, WaypointSerializer_V7
// and _V9.cpp). This is our own code.
#include "core/math.h"
#include "core/result.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spline {

using WayId = std::uint32_t; // the number that Omni-bot calls UID. 0 is none
using NavFlags = std::uint64_t;

// NavigationFlags.h and ET_NavigationFlags.h
namespace nav {
constexpr NavFlags bit(int n) { return NavFlags{1} << n; }
constexpr NavFlags axis = bit(0), allies = bit(1), team_only = bit(4), closed = bit(5), crouch = bit(6), door = bit(7), jump_gap = bit(8), climb = bit(9),
                   sneak = bit(10), elevator = bit(11), teleport = bit(12), jump_low = bit(18), dynamic = bit(19), prone = bit(20), in_water = bit(21),
                   under_water = bit(22), jump = bit(27), infiltrator = bit(30), block_wall = bit(37), block_bridge = bit(38), sprint = bit(39),
                   block_water = bit(40), disguise = bit(48), strafe_left = bit(51), strafe_right = bit(52), use_path = bit(54);
} // namespace nav

struct NavFlagInfo {
    NavFlags flag;
    const char* name;  // as in the commands of Omni-bot
    const char* title;
    const char* text;
    bool old = false;  // ET_Game::DeprecatedNavigationFlags. Goals do this now
    const char* goal = nullptr; // the type of goal that replaces it
};
const std::vector<NavFlagInfo>& nav_flags();
std::string flags_text(NavFlags flags); // "CROUCH DOOR", unknown bits in hex
NavFlags old_flags();

struct Waypoint {
    WayId id = 0;
    std::array<float, 3> position{}; // where the origin of a player is: 24 above the floor
    std::array<float, 3> facing{};   // zero for none
    float radius = 35;
    NavFlags flags = 0;
    std::string name;
    std::vector<std::pair<std::string, std::string>> properties;
    std::vector<WayId> links; // one way each, in the order of the file
    bool generated = false;   // made by the editor and never touched. Not in the file of Omni-bot

    Vec3 at() const { return {position[0], position[1], position[2]}; }
    void place(Vec3 p) { position = {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)}; }
    bool has(NavFlags f) const { return (flags & f) == f; }
    bool linked(WayId to) const;
    friend bool operator==(const Waypoint&, const Waypoint&) = default;
};
using WaypointPtr = std::shared_ptr<const Waypoint>;

// Copying one is cheap, because the points are shared.
struct NavMap {
    int version = 8; // of the file. 7, 8 and 9 can be read, 8 and 9 written
    std::string time, comment;
    std::array<float, 6> bounds{}; // of the world, as Omni-bot saved them
    std::vector<WaypointPtr> points;
    WayId next_id = 1;

    bool empty() const { return points.empty(); }
    friend bool operator==(const NavMap&, const NavMap&) = default;
};
// Where each point is in the list.
using WayIndex = std::unordered_map<WayId, std::uint32_t>;
WayIndex index_of(const NavMap& nav);

constexpr std::size_t max_waypoints = 65536;
constexpr std::size_t max_way_size = std::size_t{64} << 20;

struct ReadWay {
    NavMap nav;
    std::vector<std::string> notes; // what was repaired
};
Result<ReadWay> read_way(std::string_view data);
// Omni-bot takes the flags 17 and 23 away when it reads version 8, so they need version 9.
void use_version(NavMap& nav, int version);

// Fails when a point does not fit into the format, such as 256 links in version 8.
Result<std::string> write_way(const NavMap& nav, int version);
Result<ReadWay> read_way_csv(std::string_view text);
Result<std::string> write_way_csv(const NavMap& nav);

// Points, links, flags and names are the same. Versions and dates may differ.
bool same_ways(const NavMap& a, const NavMap& b, std::string* reason = nullptr);

} // namespace spline
