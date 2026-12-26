#include "bots/team_base.h"

#include "core/platform.h"
#include "map/check.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <queue>

namespace spline {
namespace {

using Cell = std::pair<int, int>;
struct Reached {
    double z = 0, way = 0;
    Cell from;
};
constexpr double fine = 16, apart = 56; // players are 36 wide, and a door may be 56

// All places that somebody can walk to from here, on a grid around it.
std::map<Cell, Reached> spread(const NavWorld& world, Vec3 from, double grid, double reach, std::size_t most) {
    std::map<Cell, Reached> out;
    using Item = std::pair<double, Cell>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    out[{0, 0}] = {from.z, 0, {0, 0}};
    queue.push({0, {0, 0}});
    while (!queue.empty() && out.size() < most) {
        const auto [way, at] = queue.top();
        queue.pop();
        const Reached here = out[at];
        if (way > here.way) continue;
        const Vec3 feet{from.x + at.first * grid, from.y + at.second * grid, here.z};
        for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) {
            if (!dx && !dy) continue;
            const Cell next{at.first + dx, at.second + dy};
            const double cost = way + grid * (dx && dy ? 1.4142 : 1);
            if (std::max(std::abs(next.first), std::abs(next.second)) * grid > reach) continue;
            if (const auto old = out.find(next); old != out.end() && old->second.way <= cost + 0.01) continue;
            Vec3 to{from.x + next.first * grid, from.y + next.second * grid, here.z};
            NavWorld::Floor floor;
            if (!world.floor_below(to, 40, floor)) continue;
            to.z = floor.z;
            const auto walk = world.walk(feet, to);
            if (!walk.ok || walk.stance != 0 || (walk.marks & ~NavWorld::door)) continue;
            out[next] = {to.z, cost, at};
            queue.push({cost, next});
        }
    }
    return out;
}

} // namespace

Result<BasePlan> plan_base(const NavWorld& world, const MapContent& map, const BaseSpec& spec) {
    BasePlan out;
    const int count = std::clamp(spec.count, 1, most_in_base);
    // The click may be close to a wall, so the nearest place with room counts.
    std::optional<Vec3> start;
    for (int ring = 0; ring <= 6 && !start; ++ring) {
        for (int x = -ring; x <= ring && !start; ++x) for (int y = -ring; y <= ring && !start; ++y) {
            if (std::max(std::abs(x), std::abs(y)) != ring) continue;
            NavWorld::Floor floor;
            const Vec3 p = spec.place + Vec3{x * 8.0, y * 8.0, 8};
            if (world.floor_below(p, 64, floor) && floor.stance == 0 && !floor.marks) start = Vec3{p.x, p.y, floor.z};
        }
    }
    if (!start) return Error{ErrorCode::invalid_argument, "there is no floor with room for a player here.", "", "Click on the floor, away from walls."};
    std::vector<Vec3> taken; // by other things
    for (const Entity& e : map.entities) {
        const std::string* place = e.find("origin");
        Vec3 p;
        const std::string kind = ascii_lower(e.classname());
        const bool stands = kind.starts_with("team_ctf_") || kind.starts_with("info_player_d") || kind.starts_with("misc_cabinet") || kind == "misc_mg42" || kind == "misc_aagun";
        if (stands && place && std::sscanf(place->c_str(), "%lf %lf %lf", &p.x, &p.y, &p.z) == 3) taken.push_back(p);
    }
    const double side = std::ceil(std::sqrt(count)) * apart;
    const auto near = spread(world, *start, fine, side * 2.5 + 256, 24000);
    // A block of rows first, then whatever is close.
    std::vector<std::pair<double, Cell>> order;
    const int step = 4;
    for (const auto& [cell, r] : near) {
        const double square = std::max(std::abs(cell.first), std::abs(cell.second)) * fine;
        const bool row = cell.first % step == 0 && cell.second % step == 0;
        order.emplace_back(r.way + square * 0.5 + (row && square <= side * 0.75 ? 0 : side), cell);
    }
    std::sort(order.begin(), order.end());
    for (const auto& [cost, cell] : order) {
        if (static_cast<int>(out.feet.size()) == count) break;
        const Vec3 p{start->x + cell.first * fine, start->y + cell.second * fine, near.at(cell).z};
        const auto close = [&](Vec3 q) { return std::hypot(p.x - q.x, p.y - q.y) < apart - 0.5 && std::abs(p.z - q.z) < 80; };
        if (std::any_of(out.feet.begin(), out.feet.end(), close) || std::any_of(taken.begin(), taken.end(), close)) continue;
        // Some room to each side, so that nobody starts with the nose at a wall.
        bool room = true;
        for (const double dx : {-6.0, 6.0}) for (const double dy : {-6.0, 6.0}) {
            NavWorld::Floor floor;
            room &= world.floor_below(p + Vec3{dx, dy, 0}, 24, floor) && floor.stance == 0 && !floor.marks;
        }
        if (room) out.feet.push_back(p);
    }
    if (out.feet.empty()) return Error{ErrorCode::invalid_argument, "there is no room for a spawn point here.", "", "Click where more of the floor is free."};
    if (spec.yaw) {
        out.yaw.assign(out.feet.size(), static_cast<int>(std::lround(*spec.yaw)) % 360);
        return out;
    }
    // The way out leads to the place that is the farthest walk away.
    const auto far = spread(world, *start, fine, 3072, 30000);
    Cell end{0, 0};
    for (const auto& [cell, r] : far) if (r.way > far.at(end).way) end = cell;
    const auto at = [&](Cell c) { return Vec3{start->x + c.first * fine, start->y + c.second * fine, far.at(c).z}; };
    std::vector<Vec3> way; // from the base to there
    for (Cell c = end; ; c = far.at(c).from) {
        way.push_back(at(c));
        if (c == Cell{0, 0}) break;
    }
    std::reverse(way.begin(), way.end());
    const Vec3 eye{0, 0, 60};
    for (const Vec3& p : out.feet) {
        // The farthest part of the way that can be seen from here, but not more than some steps.
        Vec3 look = way.size() > 1 ? way[std::min<std::size_t>(way.size() - 1, 4)] - way[0] : Vec3{1, 0, 0};
        for (std::size_t i = 1; i < way.size() && i <= 80; ++i) {
            const Vec3 d = way[i] - p;
            if (std::hypot(d.x, d.y) > 64 && world.trace(p + eye, way[i] + eye, {-1, -1, -1}, {1, 1, 1}, {}) >= 1) look = d;
        }
        int yaw = static_cast<int>(std::lround(std::atan2(look.y, look.x) * 180 / std::numbers::pi / 5)) * 5;
        out.yaw.push_back((yaw + 360) % 360);
    }
    return out;
}

Result<std::vector<ObjectId>> add_base(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, const BaseSpec& spec, const BasePlan& plan) {
    if (plan.feet.empty() || plan.feet.size() != plan.yaw.size()) return Error{ErrorCode::invalid_argument, "there is no spawn point to make.", "", ""};
    std::size_t areas = 0;
    const std::string usual = spec.axis ? "Axis Base" : "Allied Base", wish = spec.name.empty() ? usual : spec.name;
    std::string name = wish;
    for (int n = 2;; ++n) {
        bool used = false;
        areas = 0;
        for (const Entity& e : document.content().entities) {
            if (!iequals(e.classname(), "team_WOLF_objective")) continue;
            ++areas;
            const std::string* d = e.find("description");
            used |= d && *d == name;
        }
        if (!used) break;
        name = wish + " " + std::to_string(n);
    }
    // MAX_MULTI_SPAWNTARGETS in q_shared.h.
    if (areas >= 16) return Error{ErrorCode::invalid_argument, "the map has 16 spawn areas already, and the game takes no more.", "", "Delete one of them first."};
    std::vector<ObjectId> out;
    Vec3 middle;
    for (std::size_t i = 0; i < plan.feet.size(); ++i) {
        const Vec3 at = plan.feet[i] + Vec3{0, 0, player::below_origin};
        middle = middle + at;
        const auto id = add_point_entity(edit, catalogue, spec.axis ? "team_CTF_redspawn" : "team_CTF_bluespawn", {std::round(at.x), std::round(at.y), std::ceil(at.z)}, plan.yaw[i]);
        if (!id) return id.error();
        out.push_back(*id);
        // STARTACTIVE. Without it SelectRandomTeamSpawnPoint in g_team.c leaves the point out.
        if (auto s = edit.set_key(*id, "spawnflags", "2"); !s) return s.error();
    }
    middle = middle * (1.0 / static_cast<double>(plan.feet.size()));
    // The game takes the points that are closest to the chosen area, so it stands in their middle.
    const auto area = add_point_entity(edit, catalogue, "team_WOLF_objective", {std::round(middle.x), std::round(middle.y), std::round(middle.z)});
    if (!area) return area.error();
    if (auto s = edit.set_key(*area, "description", name); !s) return s.error();
    // DEFAULT_AXIS 1, DEFAULT_ALLIES 2, see SP_team_WOLF_objective in g_team.c.
    if (auto s = edit.set_key(*area, "spawnflags", spec.axis ? "1" : "2"); !s) return s.error();
    if (!has_view(document.content())) if (auto s = apply_fix(edit, out[0], Fix::add_view); !s) return s.error();
    out.push_back(*area);
    return out;
}

} // namespace spline
