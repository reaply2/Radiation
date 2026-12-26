#pragma once
// Is the map fair? How long each team walks to each objective, and which spawn
// points can be shot at from places that the enemy reaches first.
#include "bots/bot_script.h"
#include "bots/routes.h"

namespace spline {

struct BalanceRow {
    std::string name;      // of the objective
    ObjectId object = 0;
    Vec3 at;
    int attackers = 6;     // 2 Axis, 4 Allies, 6 both
    double axis = 0, allies = 0; // seconds without sprinting. Below 0 when nobody gets there
    bool later = false;    // only after something is built or blown up
    std::string problem;   // empty when it is fine
};
struct SeenSpawns {
    int team = 0;          // whose points these are
    int seen = 0, all = 0;
    ObjectId spawn = 0;    // one of them
    Vec3 from;             // where an enemy stands, at the height of the eyes
    bool from_spawn = false; // even from a spawn point of the enemy
};
struct Balance {
    std::vector<BalanceRow> rows;
    std::vector<SeenSpawns> seen;
    std::vector<std::string> notes;
    int problems = 0;
};
// `surfaces` are those of the players. Uses these waypoints, or makes some for itself when there are none.
Result<Balance> check_balance(const MapContent& map, const SurfaceLookup& surfaces, const NavMap& ways, JobSystem& jobs, Job* job = nullptr);

} // namespace spline
