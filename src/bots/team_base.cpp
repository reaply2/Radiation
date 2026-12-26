#include "bots/team_base.h"

#include "core/platform.h"
#include "map/cabinet.h"
#include "map/check.h"
#include "map/group.h"
#include "script/templates.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numbers>
#include <queue>
#include <set>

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

using Spot = BasePlan::Spot;

// Is the floor free around a place, seen from its front? Everything at the height of the place.
bool level(const NavWorld& world, const Spot& s, std::initializer_list<std::pair<double, double>> points) {
    const double a = s.yaw * std::numbers::pi / 180;
    const Vec3 ahead{std::cos(a), std::sin(a), 0}, left{-ahead.y, ahead.x, 0};
    for (const auto& [x, y] : points) {
        const Vec3 p = s.at + ahead * x + left * y;
        NavWorld::Floor floor;
        if (!world.floor_below(p + Vec3{0, 0, 8}, 24, floor) || floor.stance != 0 || floor.marks || std::abs(floor.z - s.at.z) > 4) return false;
        if (world.trace(s.at + Vec3{0, 0, 40}, p + Vec3{0, 0, 40}, {-1, -1, -1}, {1, 1, 1}, {}) < 1) return false;
    }
    return true;
}

// A straight piece of wall with free floor in front of it, as close as possible.
std::optional<Spot> at_wall(const NavWorld& world, const std::map<Cell, Reached>& near, Vec3 start, double half, double away, double front, const std::vector<Vec3>& taken) {
    std::vector<std::pair<double, Cell>> order;
    for (const auto& [cell, r] : near) order.emplace_back(r.way, cell);
    std::sort(order.begin(), order.end());
    for (const auto& [way, cell] : order) {
        const Vec3 feet{start.x + cell.first * fine, start.y + cell.second * fine, near.at(cell).z}, eye = feet + Vec3{0, 0, 40};
        for (const Vec3 to_wall : {Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}}) {
            const Vec3 side{-to_wall.y, to_wall.x, 0};
            constexpr double look = 48;
            const auto reach = [&](double along, double up) {
                const Vec3 from = eye + side * along + Vec3{0, 0, up};
                return look * world.trace(from, from + to_wall * look, {-0.5, -0.5, -0.5}, {0.5, 0.5, 0.5}, {});
            };
            const double far = reach(0, 0);
            if (far >= look - 0.01) continue;
            bool flat = true;
            for (const double along : {-half, -half / 2, half / 2, half}) for (const double up : {-24.0, 24.0}) flat = flat && std::abs(reach(along, up) - far) < 0.75;
            if (!flat) continue;
            Spot s{feet + to_wall * (far + 0.5 - away), std::atan2(-to_wall.y, -to_wall.x) * 180 / std::numbers::pi};
            if (!level(world, s, {{away + 20, 0}, {away + 20, half - 18}, {away + 20, 18 - half}, {front, 0}, {front, half - 18}, {front, 18 - half}})) continue;
            const bool in_the_way = std::any_of(taken.begin(), taken.end(), [&](Vec3 q) {
                const Vec3 d = q - s.at;
                return std::abs(d.z) < 96 && std::abs(dot(d, side)) < half + 24 && -dot(d, to_wall) > -40 && -dot(d, to_wall) < front + 18;
            });
            if (!in_the_way) return s;
        }
    }
    return std::nullopt;
}

} // namespace

Result<BasePlan> plan_base(const NavWorld& world, const MapContent& map, const BaseSpec& spec) {
    BasePlan out;
    const int count = std::clamp(spec.capture ? spec.count * 2 : spec.count, 1, most_in_base);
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
    out.middle = *start;
    if (spec.capture) taken.push_back(*start); // the flag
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
    taken.insert(taken.end(), out.feet.begin(), out.feet.end());
    const auto lacks = [&](const char* what) { out.missing += (out.missing.empty() ? "" : " and ") + std::string(what); };
    if (spec.cabinets) {
        // Two cabinets are 82 wide and 13 deep, see add_cabinets.
        if ((out.cabinets = at_wall(world, near, *start, 44, 8, 64, taken))) for (const double x : {0.0, 48.0}) taken.push_back(out.cabinets->at + Vec3{std::cos(out.cabinets->yaw * std::numbers::pi / 180), std::sin(out.cabinets->yaw * std::numbers::pi / 180), 0} * x);
        else lacks("the cabinets");
    }
    if (spec.post) {
        if ((out.post = at_wall(world, near, *start, 68, 20, 84, taken))) taken.push_back(out.post->at);
        else lacks("the command post");
    }
    if (spec.yaw) out.yaw.assign(out.feet.size(), static_cast<int>(std::lround(*spec.yaw)) % 360);
    if (spec.yaw && spec.nests <= 0) return out;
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
    const int nests = std::clamp(spec.nests, 0, 2);
    for (std::size_t i = 6; i + 1 < way.size() && i < 90 && static_cast<int>(out.nests.size()) < nests; ++i) {
        // Behind the last players, beside the way and along it.
        if (std::any_of(out.feet.begin(), out.feet.end(), [&](Vec3 q) { return std::hypot(way[i].x - q.x, way[i].y - q.y) < 96; })) continue;
        const Vec3 d = way[std::min(i + 8, way.size() - 1)] - way[i];
        if (std::hypot(d.x, d.y) < 1) continue;
        const double yaw = std::round(std::atan2(d.y, d.x) * 180 / std::numbers::pi / 15) * 15, a = yaw * std::numbers::pi / 180;
        for (const double beside : {112.0, -112.0, 144.0, -144.0, 80.0, -80.0}) {
            if (static_cast<int>(out.nests.size()) == nests) break;
            const Spot s{way[i] + Vec3{-std::sin(a), std::cos(a), 0} * beside, yaw};
            const auto close = [&](Vec3 q) { return std::hypot(s.at.x - q.x, s.at.y - q.y) < 128; };
            if (std::any_of(taken.begin(), taken.end(), close) || !level(world, s, {{0, 0}, {52, 0}, {-32, 72}, {-32, -72}, {-60, 0}, {-110, 0}, {-90, 24}, {-90, -24}})) continue;
            if (world.trace(way[i] + Vec3{0, 0, 60}, s.at + Vec3{0, 0, 60}, {-1, -1, -1}, {1, 1, 1}, {}) < 1) continue;
            if (world.trace(s.at + Vec3{0, 0, 50}, s.at + Vec3{std::cos(a), std::sin(a), 0} * 256 + Vec3{0, 0, 50}, {-1, -1, -1}, {1, 1, 1}, {}) < 1) continue; // nothing to shoot at but a wall
            out.nests.push_back(s), taken.push_back(s.at);
        }
    }
    if (static_cast<int>(out.nests.size()) < nests) lacks(nests - out.nests.size() == 2 ? "the MG42 nests" : "one MG42 nest");
    if (spec.yaw) return out;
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
    // One click selects all of it.
    if (auto parts = make_group(document, edit, out); !parts) return parts.error();
    if (auto s = rename_group(edit, *document.content().entities[document.locate(out[0]).entity].find("_group"), name); !s) return s.error();
    return out;
}

Result<std::vector<ObjectId>> add_whole_base(MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph, const BaseSpec& spec, const BasePlan& plan) {
    std::vector<ObjectId> out;
    if (!spec.capture) {
        auto base = add_base(document, edit, catalogue, spec, plan);
        if (!base) return base;
        out = std::move(*base);
    } else {
        if (plan.feet.empty() || plan.feet.size() != plan.yaw.size()) return Error{ErrorCode::invalid_argument, "there is no spawn point to make.", "", ""};
        const auto& all = document.content().entities;
        if (std::count_if(all.begin(), all.end(), [](const Entity& e) { return iequals(e.classname(), "team_WOLF_objective"); }) >= 16) return Error{ErrorCode::invalid_argument, "the map has 16 spawn areas already, and the game takes no more.", "", "Delete one of them first."};
        TemplateOptions flag;
        flag.id = "flag", flag.name = spec.name.empty() ? "Forward Base" : spec.name, flag.allies_attack = spec.axis, flag.place = plan.middle, flag.listed = false;
        for (std::size_t i = 0; i < plan.feet.size(); ++i) flag.spawns.emplace_back(plan.feet[i], plan.yaw[i]);
        const auto made = add_template(flag, document, edit, catalogue, graph);
        if (!made) return made.error();
        for (const ObjectId id : made->objects) if (!iequals(document.content().entities[document.locate(id).entity].classname(), "script_multiplayer")) out.push_back(id);
        if (!has_view(document.content())) if (auto s = apply_fix(edit, out.back(), Fix::add_view); !s) return s.error();
        if (auto parts = make_group(document, edit, out); !parts) return parts.error();
        if (auto s = rename_group(edit, *document.content().entities[document.locate(out[0]).entity].find("_group"), flag.name); !s) return s.error();
    }
    const std::string group = *document.content().entities[document.locate(out[0]).entity].find("_group");
    const auto belongs = [&](const std::vector<ObjectId>& ids) -> Status {
        for (const ObjectId id : ids) {
            if (auto s = edit.set_key(id, "_base", group); !s) return s;
            out.push_back(id);
        }
        return {};
    };
    if (plan.cabinets) {
        CabinetSpec c;
        c.floor = plan.cabinets->at, c.yaw = plan.cabinets->yaw;
        const auto made = add_cabinets(document, edit, catalogue, c);
        if (!made) return made.error();
        if (auto s = belongs(*made); !s) return s.error();
    }
    const Builders own = spec.capture ? Builders::both : spec.axis ? Builders::axis : Builders::allies;
    const auto post = [&](PostKind kind, const Spot& at) -> Status {
        PostSpec p;
        p.kind = kind, p.who = own, p.place = at.at, p.yaw = at.yaw;
        const auto made = add_post(p, document, edit, catalogue, graph);
        return made ? belongs(made->objects) : Status(made.error());
    };
    if (plan.post) if (auto s = post(PostKind::command_post, *plan.post); !s) return s.error();
    for (const Spot& n : plan.nests) if (auto s = post(PostKind::nest, n); !s) return s.error();
    return out;
}

std::optional<FoundBase> find_base(const MapDocument& document, ObjectId part) {
    const auto at = document.locate(part);
    if (!at.found() || at.entity == 0) return std::nullopt;
    const std::vector<Entity>& all = document.content().entities;
    const std::string* group = all[at.entity].find("_group");
    if (!group) return std::nullopt;
    FoundBase out;
    out.group = *group;
    std::size_t axis = 0, allies = 0, areas = 0;
    for (const Entity& e : all) {
        const std::string* g = e.find("_group");
        if (!g || *g != out.group) continue;
        out.parts.push_back(e.id);
        axis += iequals(e.classname(), "team_CTF_redspawn"), allies += iequals(e.classname(), "team_CTF_bluespawn");
        out.capture |= iequals(e.classname(), "team_WOLF_checkpoint");
        if (!iequals(e.classname(), "team_WOLF_objective")) continue;
        ++areas;
        if (const std::string* d = e.find("description")) out.name = *d;
    }
    if (areas != 1 || axis + allies == 0 || (axis && allies && !out.capture)) return std::nullopt;
    out.axis = axis > 0, out.points = std::max(axis, allies);
    return out;
}

Status change_base(const FoundBase& found, bool axis, const std::string& wanted, MapDocument& document, MapEdit& edit, const Catalogue& catalogue, Graph& graph) {
    if (found.capture) return Error{ErrorCode::invalid_argument, "this base belongs to whoever takes its flag.", "", "Who has it at first is in the script, in the event \"spawn\" of the flag."};
    const auto& all = document.content().entities;
    std::string name = wanted;
    std::erase_if(name, [](char c) { return c == '"' || c == '\\' || static_cast<unsigned char>(c) < 32; });
    // A usual name says which team it is, so it changes along.
    const std::string usual = found.axis ? "Axis Base" : "Allied Base", fresh = axis ? "Axis Base" : "Allied Base";
    if (name.empty()) name = fresh;
    else if (axis != found.axis && name.starts_with(usual)) name = fresh + name.substr(usual.size());
    const auto used = [&](const std::string& n) { return std::any_of(all.begin(), all.end(), [&](const Entity& e) { const std::string *d = e.find("description"), *g = e.find("_group"); return iequals(e.classname(), "team_WOLF_objective") && d && *d == n && !(g && *g == found.group); }); };
    if (used(name)) {
        std::string stem = name;
        if (const auto digits = stem.find_last_not_of("0123456789"); digits != std::string::npos && digits > 0 && digits + 1 < stem.size() && stem[digits] == ' ') stem.resize(digits);
        for (int n = 2; used(name); ++n) name = stem + " " + std::to_string(n);
    }
    for (const ObjectId id : found.parts) {
        const Entity& e = all[document.locate(id).entity];
        const std::string kind(e.classname());
        if (iequals(kind, "team_CTF_redspawn") || iequals(kind, "team_CTF_bluespawn")) {
            if (auto s = edit.set_key(id, "classname", axis ? "team_CTF_redspawn" : "team_CTF_bluespawn"); !s) return s;
        } else if (iequals(kind, "team_WOLF_objective")) {
            // DEFAULT_AXIS 1, DEFAULT_ALLIES 2, see SP_team_WOLF_objective in g_team.c.
            const std::string* flags = e.find("spawnflags");
            const int rest = (flags ? std::atoi(flags->c_str()) : 0) & ~3;
            if (auto s = edit.set_key(id, "spawnflags", std::to_string(rest | (axis ? 1 : 2))); !s) return s;
            if (auto s = edit.set_key(id, "description", name); !s) return s;
        }
    }
    if (axis != found.axis) {
        const Builders was = found.axis ? Builders::axis : Builders::allies;
        std::vector<ObjectId> posts;
        std::set<std::string> seen;
        for (const Entity& e : all) {
            const std::string *b = e.find("_base"), *g = e.find("_group");
            if (b && *b == found.group && g && e.find("_post") && seen.insert(*g).second) posts.push_back(e.id);
        }
        for (const ObjectId id : posts) {
            const auto post = find_post(document, graph, id);
            // One that is ready belongs to nobody.
            if (!post || post->spec.who != was || (post->spec.kind == PostKind::nest && post->spec.ready)) continue;
            PostSpec spec = post->spec;
            spec.who = axis ? Builders::axis : Builders::allies;
            if (const auto made = change_post(*post, spec, document, edit, catalogue, graph); !made) return made.error();
        }
    }
    return found.group.starts_with(found.name) || found.name.starts_with(found.group) ? rename_group(edit, found.group, name) : Status();
}

} // namespace spline
