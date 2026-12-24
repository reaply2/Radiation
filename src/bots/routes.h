#pragma once
// Which way bots take, and what is wrong with the waypoints. The rules are
// those of PathPlannerWaypoint.cpp and ET_PathCheck in Omni-bot 0.83.
#include "bots/goals.h"
#include "bots/nav_generate.h"

#include <optional>

namespace spline {

struct Traveller {
    int team = 0;               // 2 Axis, 4 Allies, 0 for anybody
    bool disguised = false;     // a covert ops in the uniform of the enemy
    NavWorld::State state;      // walls that are gone and things that are built
};

// The points with their links as numbers in the list, and which links something
// can close. Made once for a set of points and a map.
class WayGraph {
public:
    WayGraph() = default;
    WayGraph(const NavMap& nav, const NavWorld* world);

    struct Link {
        std::uint32_t to = 0;
        float length = 0;
        bool gate = false; // may be closed by something in the map
    };
    std::span<const Link> links(std::uint32_t point) const { return std::span(links_).subspan(first_[point], first_[point + 1] - first_[point]); }
    std::size_t size() const { return points_.size(); }
    const Waypoint& point(std::uint32_t i) const { return *points_[i]; }
    std::optional<std::uint32_t> find(WayId id) const;
    // The nearest point that is not closed, preferring one with a free line to the place.
    std::optional<std::uint32_t> nearest(Vec3 place, const Traveller& who, double at_most = 1024) const;
    bool open(std::uint32_t from, const Link& link, const Traveller& who) const;

    struct Route {
        std::vector<std::uint32_t> points;
        double length = 0, cost = 0;
    };
    std::optional<Route> route(std::uint32_t from, std::uint32_t to, const Traveller& who) const;
    // The cost to each point. Infinity where nobody gets.
    std::vector<float> costs(std::span<const std::uint32_t> from, const Traveller& who) const;
    // Groups of points that reach each other, by point.
    std::vector<std::uint32_t> islands(const Traveller& who) const;

private:
    std::vector<WaypointPtr> points_;
    std::vector<std::uint32_t> first_{0};
    std::vector<Link> links_;
    WayIndex index_;
    const NavWorld* world_ = nullptr;
};

enum class WayFix { none, remove_point, remove_link, link_back, smaller_radius, clear_old_flags };
struct WayProblem {
    Severity severity = Severity::warning;
    std::string message, hint;
    WayId point = 0, other = 0; // other when it is about a link
    std::string goal{};           // when it is about a goal
    WayFix fix = WayFix::none;
};
struct WayCheck {
    const NavWorld* world = nullptr; // without it only the points are checked
    const GoalFile* goals = nullptr;
    std::vector<SpawnPlace> spawns;
};
std::vector<WayProblem> check_ways(const NavMap& nav, const WayGraph& graph, const WayCheck& with, Job* job = nullptr);

} // namespace spline
