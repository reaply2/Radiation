#include "bots/balance.h"

#include "core/platform.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spline {
namespace {

// g_speed 320 and runSpeedScale 0.8, see g_main.c and ClientSpawn in g_client.c.
constexpr double run_speed = 320 * 0.8;
constexpr double eyes = 64; // 40 above the origin (viewheight in bg_pmove.c), which is 24 above the feet

std::string seconds(double s) {
    return std::to_string(std::max(1L, std::lround(s))) + (std::lround(s) <= 1 ? " second" : " seconds");
}

} // namespace

Result<Balance> check_balance(const MapContent& map, const SurfaceLookup& surfaces, const NavMap& ways, JobSystem& jobs, Job* job) {
    Balance out;
    const auto stop = [&] { return job && job->cancel_requested(); };
    std::vector<SpawnPlace> spawns = spawn_places(map);
    // Points that a script switches on later do not count at the start (STARTACTIVE is 2).
    std::vector<SpawnPlace> first = spawns;
    std::erase_if(first, [&](const SpawnPlace& s) {
        const auto e = std::find_if(map.entities.begin(), map.entities.end(), [&](const Entity& x) { return x.id == s.entity; });
        const std::string* flags = e == map.entities.end() ? nullptr : e->find("spawnflags");
        return s.teams != 6 && !(flags && std::atoi(flags->c_str()) & 2);
    });
    if (!first.empty()) spawns = std::move(first);
    for (const int team : {2, 4}) {
        if (std::none_of(spawns.begin(), spawns.end(), [&](const SpawnPlace& s) { return s.teams & team; })) return Error{ErrorCode::invalid_argument, std::string("the ") + (team == 2 ? "Axis" : "Allies") + " have no spawn point.", "", "Place a team base for each team first."};
    }
    const NavWorld world = NavWorld::build(map, surfaces);
    NavMap made;
    const NavMap* nav = &ways;
    if (ways.points.empty()) {
        auto g = generate_waypoints(world, map, {}, {}, jobs, job);
        if (!g) return g.error();
        made = std::move(g->nav);
        nav = &made;
    }
    if (stop()) return Error{ErrorCode::cancelled, "cancelled.", "", ""};
    const WayGraph graph(*nav, &world);
    // Walls that are gone and things that are built, for a second look at what nobody reaches at first.
    NavWorld::State later;
    for (const NavWorld::Solid& s : world.solids()) if (s.kind == SolidKind::wall || s.kind == SolidKind::built) later.insert(s.entity);

    std::vector<float> costs[2][2]; // by team, at first and later
    for (int t = 0; t < 2; ++t) {
        for (int l = 0; l < 2; ++l) {
            Traveller who;
            who.team = t ? 4 : 2;
            if (l) who.state = later;
            std::vector<std::uint32_t> from;
            for (const SpawnPlace& s : spawns) if (s.teams & who.team) if (const auto n = graph.nearest(s.feet, who, 512)) from.push_back(*n);
            std::sort(from.begin(), from.end());
            from.erase(std::unique(from.begin(), from.end()), from.end());
            if (from.empty() && !l) out.notes.push_back(std::string("Nobody can walk away from the spawn points of the ") + (t ? "Allies." : "Axis."));
            costs[t][l] = graph.costs(from, who);
        }
    }
    if (stop()) return Error{ErrorCode::cancelled, "cancelled.", "", ""};

    // The objectives. Something that is built and blown up counts once.
    for (const GameGoal& g : game_goals(map)) {
        if (g.type != "BUILD" && g.type != "PLANT" && g.type != "FLAG" && g.type != "CHECKPOINT") continue;
        std::string name = g.name.substr(g.type.size() + 1);
        std::replace(name.begin(), name.end(), '_', ' ');
        if (g.type == "PLANT" && std::any_of(out.rows.begin(), out.rows.end(), [&](const BalanceRow& r) { return r.name == name; })) continue;
        BalanceRow row;
        row.name = name, row.object = g.entity, row.at = g.position, row.attackers = g.teams & 6;
        double at[2]{-1, -1};
        for (int l = 0; l < 2; ++l) {
            Traveller anybody;
            if (l) anybody.state = later;
            const auto n = graph.nearest(g.position, anybody, 512);
            if (!n) continue;
            const double extra = length(graph.point(*n).at() - g.position);
            for (int t = 0; t < 2; ++t) {
                if (at[t] >= 0) continue;
                if (const float c = costs[t][l][*n]; std::isfinite(c)) at[t] = (c + extra) / run_speed, row.later |= l == 1;
            }
        }
        row.axis = at[0], row.allies = at[1];
        const char* teams[]{"Axis", "Allies"};
        for (int t = 0; t < 2; ++t) if (at[t] < 0 && (row.attackers & (t ? 4 : 2))) row.problem = std::string("The ") + teams[t] + " cannot get there.";
        if (row.problem.empty() && at[0] >= 0 && at[1] >= 0) {
            const int quick = at[0] < at[1] ? 0 : 1;
            const double less = at[quick], more = at[1 - quick];
            const bool one_attacks = row.attackers == 2 || row.attackers == 4;
            const int attacker = row.attackers == 2 ? 0 : 1;
            if (one_attacks && quick == attacker && more - less > 3) row.problem = std::string("The ") + teams[attacker] + " attack here, and arrive " + seconds(more - less) + " before anybody can defend it.";
            else if (more - less > 5 && more > less * (one_attacks ? 4 : 2)) row.problem = std::string("It is much closer for the ") + teams[quick] + ".";
        }
        out.problems += !row.problem.empty();
        out.rows.push_back(std::move(row));
    }
    if (out.rows.empty()) out.notes.push_back("The map has no objectives yet, so only the spawn points were checked.");

    // One looks through clip and the like. Doors count as open.
    const NavWorld sight = NavWorld::build(map, [&](std::string_view shader) {
        const std::string name = ascii_lower(shader);
        SurfaceKind kind = surfaces(shader);
        if (name.find("common/") != std::string::npos && name.find("caulk") == std::string::npos) kind.solid = false;
        kind.water = kind.ladder = false;
        return kind;
    });
    const auto sees = [&](Vec3 a, Vec3 b) { return length(a - b) < 8192 && sight.trace(a, b, {}, {}, {}) >= 1; };
    for (int t = 0; t < 2; ++t) {
        const int team = t ? 4 : 2;
        SeenSpawns seen;
        seen.team = team;
        double best = std::numeric_limits<double>::infinity();
        std::vector<std::pair<Vec3, double>> enemy; // where they stand, and after how long
        for (const SpawnPlace& s : spawns) if (s.teams == 6 - team) enemy.emplace_back(s.feet + Vec3{0, 0, eyes}, -1);
        for (std::uint32_t n = 0; n < graph.size(); ++n) {
            const double mine = costs[t][0][n] / run_speed, theirs = costs[1 - t][0][n] / run_speed;
            if (std::isfinite(theirs) && theirs + 3 < mine) enemy.emplace_back(graph.point(n).at() + Vec3{0, 0, eyes - player::below_origin}, theirs);
        }
        for (const SpawnPlace& s : spawns) {
            if (s.teams != team) continue;
            if (stop()) return Error{ErrorCode::cancelled, "cancelled.", "", ""};
            ++seen.all;
            bool any = false;
            for (const auto& [at, when] : enemy) {
                if (when >= best && any) continue;
                if (!sees(at, s.feet + Vec3{0, 0, eyes})) continue;
                any = true;
                if (when < best) best = when, seen.from = at, seen.spawn = s.entity, seen.from_spawn = when < 0;
            }
            seen.seen += any;
        }
        if (seen.seen) out.seen.push_back(seen), ++out.problems;
    }
    return out;
}

} // namespace spline
