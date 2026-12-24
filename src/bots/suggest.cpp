// What the map offers to bots, and where goals make sense.
#include "bots/bot_script.h"
#include "map/brush_geometry.h"
#include "map/scene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

namespace spline {

namespace {

int number_of(const Entity& e, std::string_view key, int otherwise = 0) {
    const std::string* v = e.find(key);
    return v ? std::atoi(v->c_str()) : otherwise;
}

Aabb box_of(const Entity& e) {
    Aabb out;
    for (const PrimitivePtr& p : e.primitives) out.add(bounds_of(*p));
    Vec3 at;
    if (const std::string* origin = e.find("origin"); out.empty() && origin && parse_vector(*origin, at)) out.add(at);
    return out;
}

// _GetEntityName: track, scriptname, targetname, message
std::string name_of(const Entity& e) {
    for (const char* key : {"track", "scriptname", "targetname", "message"}) {
        if (const std::string* v = e.find(key); v && !v->empty()) return goal_word(*v);
    }
    return {};
}

std::string text_of(const Entity& e, std::string_view key) {
    const std::string* v = e.find(key);
    return v ? *v : std::string();
}

} // namespace

std::vector<GameGoal> game_goals(const MapContent& map) {
    std::vector<GameGoal> out;
    std::map<std::string, std::vector<const Entity*>> named;
    for (const Entity& e : map.entities) {
        if (const std::string* n = e.find("targetname"); n && !n->empty()) named[*n].push_back(&e);
    }
    const auto add = [&](std::string type, const std::string& name, int teams, Vec3 at, const Entity& e, const Entity& script) {
        if (name.empty()) return;
        std::string full = type + "_" + name;
        // The second one of a name gets a number (MapGoal::GenerateName).
        const std::string first = full;
        for (int n = 1; std::any_of(out.begin(), out.end(), [&](const GameGoal& g) { return g.name == full; }); ++n) full = first + "_" + std::to_string(n);
        out.push_back({full, std::move(type), teams, at, e.id, text_of(script, "scriptname")});
    };
    for (const Entity& e : map.entities) {
        const std::string_view kind = e.classname();
        const Aabb box = box_of(e);
        if (box.empty()) continue;
        const Vec3 at = box.center();
        if (kind == "team_CTF_redflag") add("FLAG", name_of(e), 4, at, e, e);
        else if (kind == "team_CTF_blueflag") add("FLAG", name_of(e), 2, at, e, e);
        else if (kind == "team_WOLF_checkpoint") add("CHECKPOINT", name_of(e), 6, at, e, e);
        else if (kind == "script_mover") add("MOVER", name_of(e), number_of(e, "spawnflags") & 32 ? 4 : number_of(e, "spawnflags") & 64 ? 2 : 6, at, e, e);
        else if (kind == "misc_cabinet_health") add("HEALTHCAB", name_of(e), 6, at, e, e);
        else if (kind == "misc_cabinet_supply") add("AMMOCAB", name_of(e), 6, at, e, e);
        else if (kind == "misc_mg42") {
            add("MOUNTMG42", name_of(e), 6, at, e, e);
            add("REPAIRMG42", name_of(e), 6, at, e, e);
        } else if (kind == "trigger_objective_info") {
            const auto targets = named.find(text_of(e, "target"));
            if (targets == named.end()) continue;
            const std::string name = name_of(e);
            const int flags = number_of(e, "spawnflags");
            int build = 0;
            const Entity *built = nullptr, *wall = nullptr;
            for (const Entity* t : targets->second) {
                if (t->classname() == "func_constructible") {
                    const int who = number_of(*t, "spawnflags"); // 4 Axis, 8 Allies
                    build |= who & 4 ? 2 : 0;
                    build |= who & 8 ? 4 : 0;
                    built = t;
                } else if (t->classname() == "func_explosive") {
                    wall = t;
                }
            }
            if (built && build) {
                add("BUILD", name, build, at, e, *built);
                // Bot_Util_AddGoal("plant"): dynamite and satchels work from class 2 on, and class 1 counts as a satchel here.
                const int destroy = build == 6 ? 6 : 6 & ~build;
                add("PLANT", name, destroy, box_of(*built).empty() ? at : box_of(*built).center(), *built, *built);
            }
            // Class 2 is for satchels, 3 for dynamite (g_constructible_classes in g_mover.c).
            // A wall with health 0 breaks from dynamite, but the game tells bots that it cannot.
            const bool breaks = wall && (text_of(*wall, "health").empty() || number_of(*wall, "health") > 0);
            if (breaks && number_of(*wall, "constructible_class") >= 2) add("PLANT", name, flags & 2 ? 2 : 4, box_of(*wall).center(), *wall, *wall);
        }
    }
    return out;
}

std::vector<Suggestion> suggest_goals(const MapContent& map, const std::vector<GameGoal>& game, const GoalFile& have, const WayGraph& ways, const NavWorld& world, Job* job) {
    std::vector<Suggestion> out;
    if (ways.size() == 0) return out;
    const auto stop = [&] { return job && job->cancel_requested(); };
    const auto near = [&](const std::string& type, Vec3 at) { // one of this type is there already
        const auto close = [&](const BotGoal& g) { return g.type() == type && g.position() && length(*g.position() - at) < 96; };
        return std::any_of(have.goals.begin(), have.goals.end(), [&](const BotGoalPtr& g) { return g->goal && close(*g); }) || std::any_of(out.begin(), out.end(), [&](const Suggestion& s) { return close(s.goal); });
    };
    const auto offer = [&](const std::string& type, const std::string& name, Vec3 at, std::optional<Vec3> look, int teams, std::string why) {
        if (near(type, at)) return false;
        BotGoal g = make_goal(type, name, at, look, teams);
        GoalFile all = have;
        for (const Suggestion& s : out) all.goals.push_back(std::make_shared<const BotGoal>(s.goal));
        g.name = all.free_name(g.name);
        out.push_back({std::move(g), std::move(why)});
        return true;
    };

    // Where documents go (Touch_flagonly_multiple in g_trigger.c).
    for (const Entity& e : map.entities) {
        if (e.classname() != "trigger_flagonly_multiple" && e.classname() != "trigger_flagonly") continue;
        const Aabb box = box_of(e);
        if (box.empty()) continue;
        const int flags = number_of(e, "spawnflags"); // 1 takes the red flag, 2 the blue one
        std::string name = name_of(e);
        if (name.empty()) name = "goal";
        offer("CAPPOINT", name, {box.center().x, box.center().y, box.min.z + player::below_origin}, std::nullopt, flags & 1 ? 4 : flags & 2 ? 2 : 6, "Bots bring what they carry here.");
    }

    // Spots around each objective, from where it can be seen.
    std::vector<std::uint32_t> starts[2];
    for (const SpawnPlace& s : spawn_places(map)) {
        const auto p = ways.nearest(s.feet + Vec3{0, 0, player::below_origin}, {}, 512);
        if (p && s.teams & 2) starts[0].push_back(*p);
        if (p && s.teams & 4) starts[1].push_back(*p);
    }
    NavWorld::State gone;
    for (const NavWorld::Solid& s : world.solids()) {
        if (s.kind == SolidKind::wall) gone.insert(s.entity);
    }
    const std::vector<float> from_team[2] = {ways.costs(starts[0], {0, false, gone}), ways.costs(starts[1], {0, false, gone})};
    const Vec3 eyes{0, 0, 24};
    for (const GameGoal& g : game) {
        if (stop()) break;
        if (g.type != "PLANT" && g.type != "FLAG" && g.type != "CHECKPOINT") continue;
        const int attackers = g.teams & 6, defenders = attackers == 6 ? 6 : 6 & ~attackers;
        const std::string name = g.name.substr(g.type.size() + 1);
        struct Spot {
            std::uint32_t point;
            double distance, up;
            bool cover;
        };
        std::vector<Spot> spots;
        for (std::uint32_t i = 0; i < ways.size(); ++i) {
            const Waypoint& w = ways.point(i);
            if (w.flags & (nav::climb | nav::door | nav::in_water | nav::under_water | nav::closed | nav::elevator | nav::teleport)) continue;
            const Vec3 at = w.at(), d = g.position - at;
            const double far_away = length(d);
            if (far_away < 96 || far_away > 4000 || std::abs(d.z) > far_away * 0.7) continue;
            // The thing itself stands around its own middle.
            const double seen = world.trace(at + eyes, g.position, {-1, -1, -1}, {1, 1, 1}, gone);
            if (seen * far_away < far_away - 128) continue;
            int walls = 0;
            for (const Vec3 side : {Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}}) walls += world.trace(at, at + side * 96, {-1, -1, -1}, {1, 1, 1}, gone) < 1;
            spots.push_back({i, far_away, -d.z, walls > 0});
        }
        const auto look = [&](std::uint32_t p) { return normalized(g.position - ways.point(p).at() - eyes); };
        const auto pick = [&](const char* type, int teams, double nearest, double farthest, int most, const std::function<double(const Spot&)>& value, const std::string& why) {
            std::vector<const Spot*> order;
            for (const Spot& s : spots) {
                if (s.distance >= nearest && s.distance <= farthest) order.push_back(&s);
            }
            std::stable_sort(order.begin(), order.end(), [&](const Spot* a, const Spot* b) { return value(*a) > value(*b); });
            // Those that are there already count.
            std::vector<Vec3> taken;
            for (const BotGoalPtr& have_one : have.goals) {
                if (have_one->goal && have_one->name.starts_with(std::string(type) + "_" + name) && have_one->position()) taken.push_back(*have_one->position()), most = std::max(most - 1, 0);
            }
            for (const Spot* s : order) {
                if (most == 0) break;
                const Vec3 at = ways.point(s->point).at();
                if (std::any_of(taken.begin(), taken.end(), [&](Vec3 t) { return length(t - at) < 224; })) continue;
                if (!offer(type, name, at, look(s->point), teams, why)) continue;
                taken.push_back(at);
                --most;
            }
        };
        const auto side = [&](std::uint32_t p) { // above 0 when it is nearer to the attackers
            if (attackers == 6) return 0.0;
            const float a = from_team[attackers == 2 ? 0 : 1][p], d = from_team[attackers == 2 ? 1 : 0][p];
            return std::isfinite(a) && std::isfinite(d) ? static_cast<double>(d - a) : 0.0;
        };
        const std::string about = " " + name;
        pick("DEFEND", defenders, 160, 1000, 3, [&](const Spot& s) { return (s.cover ? 300 : 0) - s.distance * 0.3 - side(s.point) * 0.2 + s.up; }, "Sees" + about + " and has something at its back.");
        pick("ATTACK", attackers, 200, 1200, 3, [&](const Spot& s) { return (s.cover ? 300 : 0) - s.distance * 0.3 + side(s.point) * 0.2 + s.up; }, "Sees" + about + " on the side of the attackers.");
        pick("SNIPE", defenders, 1200, 4000, 1, [&](const Spot& s) { return (s.cover ? 200 : 0) + s.up * 2 - std::abs(s.distance - 2000) * 0.1; }, "Sees" + about + " from far away.");
        // A mine on the way of the attackers, a little before the objective.
        if (attackers != 6 && !starts[attackers == 2 ? 0 : 1].empty() && std::none_of(have.goals.begin(), have.goals.end(), [&](const BotGoalPtr& x) { return x->name.starts_with("PLANTMINE_" + name); })) {
            const auto to = ways.nearest(g.position, {}, 512);
            const auto way = to ? ways.route(starts[attackers == 2 ? 0 : 1].front(), *to, {attackers, false, gone}) : std::nullopt;
            double left = 0;
            for (std::size_t i = way ? way->points.size() : 0; i-- > 1;) {
                left += length(ways.point(way->points[i]).at() - ways.point(way->points[i - 1]).at());
                const Waypoint& w = ways.point(way->points[i - 1]);
                if (left < 300 || w.flags & ~(nav::axis | nav::allies)) continue;
                offer("PLANTMINE", name, w.at(), std::nullopt, defenders, "On the way of the attackers to" + about + ".");
                break;
            }
        }
    }
    return out;
}

std::vector<BotReaction> suggest_reactions(const std::vector<GameGoal>& game, const GoalFile& goals, const Script& script, const std::vector<Announcement>& said, const BotPlan& have) {
    std::vector<BotReaction> out;
    for (const Announcement& a : said) {
        const ScriptBlock& block = script.blocks[a.block];
        const ScriptHandler& event = block.handlers[a.handler];
        const auto is = [&](std::string_view name, std::string_view param = {}) { return event.event == name && (param.empty() || event.param() == param); };
        const auto known = [&](const BotReaction& r) { return r.text == a.text; };
        if (std::any_of(have.reactions.begin(), have.reactions.end(), known) || std::any_of(out.begin(), out.end(), known)) continue;
        for (const GameGoal& g : game) {
            if (g.type != "PLANT" || g.script.empty() || g.script != block.name) continue;
            // A thing that was built can be attacked, and one that is gone cannot.
            const bool gone = is("death") || is("destroyed"), up = is("built", "final") || is("built", "0");
            if (!gone && !up) continue;
            const std::string name = g.name.substr(6);
            BotReaction r{a.text, a.node, {}};
            for (const char* type : {"DEFEND", "ATTACK", "SNIPE", "PLANTMINE"}) {
                const std::string wish = std::string(type) + "_" + name;
                if (std::any_of(goals.goals.begin(), goals.goals.end(), [&](const BotGoalPtr& x) { return x->goal && x->name.starts_with(wish); })) r.switches.push_back({wish + ".*", 6, up});
            }
            if (!r.switches.empty()) out.push_back(std::move(r));
            break;
        }
    }
    return out;
}

std::size_t convert_old_flags(BotData& data) {
    std::size_t made = 0;
    std::vector<WayId> with;
    for (const WaypointPtr& w : data.nav.points) {
        if (!(w->flags & old_flags())) continue;
        with.push_back(w->id);
        for (const NavFlagInfo& f : nav_flags()) {
            if (!f.goal || !w->has(f.flag)) continue;
            const Vec3 look{w->facing[0], w->facing[1], w->facing[2]};
            const int teams = (w->has(nav::axis) ? 2 : 0) | (w->has(nav::allies) ? 4 : 0);
            BotGoal g = make_goal(f.goal, w->name.empty() ? std::to_string(w->id) : w->name, w->at(), look == Vec3{} ? std::nullopt : std::optional(look), teams ? teams : 6);
            if (std::any_of(data.goals.goals.begin(), data.goals.goals.end(), [&](const BotGoalPtr& o) { return o->goal && o->type() == g.type() && o->position() && length(*o->position() - w->at()) < 32; })) continue;
            g.name = data.goals.free_name(g.name);
            data.goals.goals.push_back(std::make_shared<const BotGoal>(std::move(g)));
            ++made;
        }
    }
    change_points(data.nav, with, [](Waypoint& w) { w.flags &= ~old_flags(); });
    return made;
}

} // namespace spline
