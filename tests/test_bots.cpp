// Waypoints, goals, the bot script, and making them from a map.
#include "bots/bot_script.h"
#include "core/platform.h"
#include "map/generate.h"
#include "map/io.h"
#include "script/templates.h"
#include "temp_dir.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>
#include <filesystem>

using namespace spline;
namespace fs = std::filesystem;

namespace {

NavMap sample() {
    NavMap nav;
    nav.comment = "made by hand";
    const WayId a = add_point(nav, {0, 0, 24}), b = add_point(nav, {128.25, -64, 24}), c = add_point(nav, {300, 0, 88});
    set_link(nav, a, b, LinkMode::both);
    set_link(nav, b, c, LinkMode::one_way);
    change_points(nav, {b}, [](Waypoint& w) {
        w.flags = nav::use_path | nav::door | nav::axis;
        w.name = "Front Door";
        w.radius = 12.5f;
        w.facing = {0, 1, 0};
        w.properties = {{"paththrough", "switch:Hatch"}, {"x", "y"}};
    });
    change_points(nav, {c}, [](Waypoint& w) { w.radius = 80; });
    return nav;
}

// "min max" boxes with a texture
std::string brush(Vec3 a, Vec3 b, const char* texture = "a/b") {
    char out[900];
    const auto face = [&](Vec3 p, Vec3 q, Vec3 r) {
        std::snprintf(out, sizeof out, "( %g %g %g ) ( %g %g %g ) ( %g %g %g ) %s 0 0 0 0.5 0.5 0 0 0\n", p.x, p.y, p.z, q.x, q.y, q.z, r.x, r.y, r.z, texture);
        return std::string(out);
    };
    return "{\n" + face({a.x, a.y, b.z}, {a.x, b.y, b.z}, {b.x, a.y, b.z}) + face({a.x, a.y, a.z}, {b.x, a.y, a.z}, {a.x, b.y, a.z}) + face({b.x, a.y, a.z}, {b.x, a.y, b.z}, {b.x, b.y, a.z}) +
           face({a.x, a.y, a.z}, {a.x, b.y, a.z}, {a.x, a.y, b.z}) + face({a.x, b.y, a.z}, {b.x, b.y, a.z}, {a.x, b.y, b.z}) + face({a.x, a.y, a.z}, {a.x, a.y, b.z}, {b.x, a.y, a.z}) + "}\n";
}
std::string entity(const std::string& keys, const std::string& brushes = {}) { return "{\n" + keys + "\n" + brushes + "}\n"; }

MapContent parse(const std::string& text) {
    auto map = parse_map(text);
    REQUIRE(map);
    return std::move(map->map);
}

// Two rooms of 512 with a wall between them that has a gap of 128, and what is given in it.
std::string rooms(const std::string& world = {}, const std::string& entities = {}, double gap_from = 0, double floor2 = 0) {
    std::string w = brush({-16, -16, -16}, {528, 528, 0}) + brush({528, -16, floor2 - 16}, {1056, 528, floor2}) + brush({-16, -16, 256}, {1056, 528, 272});
    w += brush({-16, -16, 0}, {0, 528, 256}) + brush({1040, -16, 0}, {1056, 528, 256}) + brush({0, -16, 0}, {1040, 0, 256}) + brush({0, 512, 0}, {1040, 528, 256});
    w += brush({512, 0, 0}, {528, 192, 256}) + brush({512, 320, 0}, {528, 512, 256});
    if (gap_from > 0) w += brush({512, 192, gap_from}, {528, 320, 256});
    return entity("\"classname\" \"worldspawn\"", w + world) + entity("\"classname\" \"team_CTF_redspawn\"\n\"origin\" \"128 256 32\"") + entity("\"classname\" \"team_CTF_bluespawn\"\n\"origin\" \"900 256 " + std::to_string(static_cast<int>(floor2) + 32) + "\"") + entities;
}

struct Made {
    MapContent map;
    NavWorld world;
    Generated result;
    WayGraph graph;
};
Made generate(const std::string& text, const NavMap& have = {}, GenerateOptions options = {}) {
    Made m;
    m.map = parse(text);
    m.world = NavWorld::build(m.map, surface_by_name);
    JobSystem jobs(4);
    auto made = generate_waypoints(m.world, m.map, have, options, jobs);
    if (!made) FAIL(made.error().text());
    m.result = std::move(*made);
    m.graph = WayGraph(m.result.nav, &m.world);
    return m;
}
std::optional<WayGraph::Route> route(const Made& m, Vec3 from, Vec3 to, const Traveller& who = {}) {
    const auto a = m.graph.nearest(from, who), b = m.graph.nearest(to, who);
    REQUIRE(a);
    REQUIRE(b);
    return m.graph.route(*a, *b, who);
}
NavFlags flags_on(const Made& m, const WayGraph::Route& r) {
    NavFlags all = 0;
    for (const auto p : r.points) all |= m.graph.point(p).flags;
    return all;
}
void no_errors(const Made& m) {
    for (const WayProblem& p : check_ways(m.result.nav, m.graph, {&m.world, nullptr, spawn_places(m.map)})) {
        INFO(p.message << " at point " << p.point);
        CHECK(p.severity != Severity::error);
    }
}

} // namespace

TEST_CASE("Waypoint files come back the same", "[bots][way]") {
    const NavMap nav = sample();
    for (const int version : {8, 9}) {
        const auto data = write_way(nav, version);
        REQUIRE(data);
        const auto back = read_way(*data);
        REQUIRE(back);
        CHECK(back->notes.empty());
        CHECK(back->nav.version == version);
        CHECK(back->nav.comment == nav.comment);
        CHECK(back->nav.next_id == nav.next_id);
        CHECK(same_ways(back->nav, nav));
        for (std::size_t cut = 0; cut < data->size(); ++cut) CHECK_FALSE(read_way(std::string_view(*data).substr(0, cut)));
    }
    const auto text = write_way_csv(nav);
    REQUIRE(text);
    CHECK(text->starts_with("1\t0,0,24\t35\t0\t\t\t\t2\n2\t128.25,-64,24\t12.5\t40000000000081\tFront Door\t0,1,0\tpaththrough: switch:Hatch | x: y\t1,3\n"));
    const auto back = read_way_csv(*text);
    REQUIRE(back);
    CHECK(same_ways(back->nav, nav));
    CHECK_FALSE(read_way_csv("1\t0,0,0\t35\t0\t\t\t\t9\n"));

    // Packed numbers end with the byte that has the high bit set.
    NavMap one;
    one.next_id = 300;
    add_point(one, {1, 2, 3});
    const auto packed = write_way(one, 9);
    REQUIRE(packed);
    CHECK(static_cast<unsigned char>((*packed)[293]) == 32); // only the number
    CHECK(static_cast<unsigned char>((*packed)[294]) == (300 & 0x7f));
    CHECK(static_cast<unsigned char>((*packed)[295]) == ((300 >> 7) | 0x80));
}

TEST_CASE("Waypoint edits keep the links right", "[bots][way]") {
    BotDocument doc;
    const auto edit = [&](const std::function<void(NavMap&)>& f) {
        REQUIRE(doc.edit("x", [&](BotData& d) {
            f(d.nav);
            return Status{};
        }));
        for (const WaypointPtr& w : doc.data().nav.points) {
            for (const WayId l : w->links) CHECK(find_point(doc.data().nav, l));
        }
    };
    edit([](NavMap& n) { n = sample(); });
    const BotData start = doc.data();
    WayId middle = 0;
    edit([&](NavMap& n) { middle = split_link(n, 2, 3); });
    CHECK(find_point(doc.data().nav, 2)->linked(middle));
    CHECK_FALSE(find_point(doc.data().nav, middle)->linked(2));
    CHECK(find_point(doc.data().nav, middle)->linked(3));
    CHECK_FALSE(find_point(doc.data().nav, 2)->linked(3));
    edit([&](NavMap& n) { CHECK(merge_points(n, {2, middle}) == 2); });
    CHECK(find_point(doc.data().nav, 2)->linked(3));
    CHECK(find_point(doc.data().nav, 1)->linked(2));
    edit([&](NavMap& n) {
        const auto made = mirror_points(n, {1, 2}, 0, 500);
        REQUIRE(made.size() == 2);
        CHECK(find_point(n, made[0])->at().x == 1000);
        CHECK(find_point(n, made[1])->linked(made[0]));
        CHECK(find_point(n, made[1])->has(nav::allies));
        CHECK_FALSE(find_point(n, made[1])->has(nav::axis));
    });
    edit([](NavMap& n) { remove_points(n, {2}); });
    CHECK(find_point(doc.data().nav, 1)->links.empty());
    const BotData end = doc.data();
    for (int i = 0; i < 4; ++i) doc.undo();
    CHECK(same_ways(doc.data().nav, start.nav));
    for (int i = 0; i < 4; ++i) doc.redo();
    CHECK(same_ways(doc.data().nav, end.nav));
    // A drag is one step, and nothing is left of one that was dropped.
    const auto steps = doc.history().size();
    for (int i = 1; i <= 5; ++i) REQUIRE(doc.preview([&](BotData& d) { change_points(d.nav, {1}, [&](Waypoint& w) { w.place({i * 10.0, 0, 24}); }); return Status{}; }));
    doc.drop_preview();
    CHECK(same_ways(doc.data().nav, end.nav));
    REQUIRE(doc.preview([](BotData& d) { change_points(d.nav, {1}, [](Waypoint& w) { w.place({77, 0, 24}); }); return Status{}; }));
    doc.keep_preview("Move");
    CHECK(doc.history().size() == steps + 1);
    doc.undo();
    CHECK(same_ways(doc.data().nav, end.nav));
}

TEST_CASE("Goal files keep what nobody edited", "[bots][goals]") {
    const std::string text = "// mine\nglobal _MG = \n{\n\tATTACK_Beach_1 = \n\t{\n\t\tAimVectors = \n\t\t{\n\t\t\t[0] = Vec3(-0.903, -0.284, 0.321),\n\t\t},\n\t\tGoalType = \"Attack\",\n\t\tPosition = Vec3(1987.902, -2410.741, 689.903),\n\t\tTeamAvailability = 4,\n\t},\n\t// a note\n\tBUILD_Ramp = \n\t{\n\t\tCreateOnLoad = 0,\n\t\tOther = TEAM.AXIS,\n\t},\n\tVersion = 1,\n};\n";
    auto read = read_goals(text);
    REQUIRE(read);
    CHECK(write_goals(*read) == text);
    const BotGoal* g = read->find("ATTACK_Beach_1");
    REQUIRE(g);
    CHECK(g->type() == "ATTACK");
    CHECK(g->teams() == 4);
    CHECK(g->position()->y == -2410.741);
    REQUIRE(g->aims().size() == 1);
    CHECK(read->find("BUILD_Ramp")->from_game());
    // One edit leaves the others alone.
    BotGoal changed = *g;
    changed.set("Position", GmValue::vec({1, 2, 3}));
    read->goals[0] = std::make_shared<const BotGoal>(changed);
    read->goals.push_back(std::make_shared<const BotGoal>(make_goal("DEFEND", "the Old-Wall", {5, 6, 7}, Vec3{0, 2, 0}, 2)));
    const std::string now = write_goals(*read);
    CHECK(now.find("Position = Vec3(1.000, 2.000, 3.000)") != std::string::npos);
    CHECK(now.find("\t// a note\n\tBUILD_Ramp = \n\t{\n\t\tCreateOnLoad = 0,\n\t\tOther = TEAM.AXIS,\n\t},") != std::string::npos);
    const auto back = read_goals(now);
    REQUIRE(back);
    REQUIRE(back->find("DEFEND_Old_Wall"));
    CHECK(back->find("DEFEND_Old_Wall")->aims().at(0).y == 1);
    CHECK(back->find("ATTACK_Beach_1")->aims().size() == 1);
    // Code cannot be written back, so it is refused.
    CHECK_FALSE(read_goals("global _MG = { a = { b = function() {} } };"));
    CHECK_FALSE(read_goals("global _MG = { };\nprint(1);"));
    // A file from nothing.
    GoalFile fresh;
    fresh.goals.push_back(read->goals.back());
    const auto first = read_goals(write_goals(fresh));
    REQUIRE(first);
    CHECK(first->goals.size() == 2); // with the version that Omni-bot asks for
}

TEST_CASE("The bot script keeps the part written by hand", "[bots][gm]") {
    BotPlan plan;
    plan.reactions.push_back({"Allies \"broke\" it!", 7, {{"DEFEND_Wall.*", 2, false}, {"ATTACK_Gate", 6, true}}});
    plan.start.push_back({"SNIPE_x", 4, false});
    plan.routes.push_back({"PLANT_Wall", {"ROUTE_a", "ROUTE_b"}, 2});
    const std::string made = update_bot_script("", plan);
    CHECK(made.find("OnTrigger( \"Allies \\\"broke\\\" it!\", SplineBots.Reaction1 );") != std::string::npos);
    CHECK(made.find("SetAvailableMapGoals( TEAM.AXIS, false, \"DEFEND_Wall.*\" );") != std::string::npos);
    CHECK(made.find("Util.Routes( { PLANT_Wall = { ROUTE_a = { Weight = 2, ROUTE_b = { }, }, }, } );") != std::string::npos);
    CHECK(made.find("\tSplineBots.OnMapLoad(); // Radiation") != std::string::npos);
    CHECK(update_bot_script(made, plan) == made);
    CHECK(triggers_of(made) == std::vector<std::string>{"Allies \"broke\" it!"});

    const std::string mine = "global Map =\r\n{\r\n\tx = 1,\r\n};\r\n// global OnMapLoad = function() {\r\nglobal OnMapLoad = function()\r\n{\r\n\tOnTrigger( \"Mine\", Map.x );\r\n};\r\n";
    CHECK(update_bot_script(mine, {}) == mine);
    std::string both = update_bot_script(mine, plan);
    CHECK(both.find("global OnMapLoad = function()\r\n{\r\n\tSplineBots.OnMapLoad(); // Radiation\r\n\tOnTrigger( \"Mine\"") != std::string::npos);
    CHECK(both.find("global Map =\r\n{\r\n\tx = 1,\r\n};") != std::string::npos);
    // Changing the plan changes only our block.
    plan.reactions.clear();
    const std::string less = update_bot_script(both, plan);
    CHECK(less.substr(less.find("// <<< Radiation")) == both.substr(both.find("// <<< Radiation")));
    CHECK(triggers_of(less) == std::vector<std::string>{"Mine"});
    // A script from when the editor was called SplineEditor is changed, and not extended.
    std::string before = both;
    for (std::size_t at = 0; (at = before.find("Radiation", at)) != std::string::npos;) before.replace(at, 9, "SplineEditor");
    CHECK(update_bot_script(before, plan) == less);
}

TEST_CASE("Bot files are saved, opened and guarded", "[bots][files]") {
    TempDir dir;
    const fs::path map = dir / "My Map.map";
    BotData data;
    data.nav = sample();
    Waypoint w = *data.nav.points[0];
    w.generated = true;
    data.nav.points[0] = std::make_shared<const Waypoint>(w);
    data.goals.goals.push_back(std::make_shared<const BotGoal>(make_goal("CAMP", "x", {1, 2, 3}, Vec3{1, 0, 0}, 6)));
    data.plan.reactions.push_back({"Hello", 3, {{"CAMP_x", 6, false}}});
    const OpenedBots nothing = open_bots(map);
    CHECK(nothing.data.empty());
    const auto saved = save_bots(map, data, nothing);
    REQUIRE(saved);
    CHECK(fs::exists(dir / "My Map_goals.gm"));
    OpenedBots back = open_bots(map);
    CHECK(back.notes.empty());
    CHECK(back.way == saved->way);
    CHECK(same_ways(back.data.nav, data.nav));
    CHECK(back.data.nav.version == 8);
    CHECK(back.data.nav.points[0]->generated);
    CHECK_FALSE(back.data.nav.points[1]->generated);
    CHECK(back.data.plan == data.plan);
    // Nothing to write the second time.
    const auto time = fs::last_write_time(dir / "My Map.way");
    REQUIRE(save_bots(map, back.data, back));
    CHECK(fs::last_write_time(dir / "My Map.way") == time);
    // Somebody else saved in between.
    dir.write("My Map_goals.gm", "global _MG = { Version = 1 };");
    BotData more = back.data;
    BotGoal g = *more.goals.goals[0];
    g.set("Radius", GmValue::number(10));
    more.goals.goals[0] = std::make_shared<const BotGoal>(g);
    const auto refused = save_bots(map, more, back);
    REQUIRE_FALSE(refused);
    CHECK(refused.error().code == ErrorCode::conflict);
    CHECK(dir.read("My Map_goals.gm") == "global _MG = { Version = 1 };");
    CHECK(save_bots(map, more, back, {.replace = true}));
    // A goal file with code stays, and the waypoints can be saved all the same.
    dir.write("My Map_goals.gm", "global _MG = { a = f() };");
    OpenedBots odd = open_bots(map);
    CHECK(odd.goals_error);
    add_point(odd.data.nav, {9, 9, 9});
    REQUIRE(save_bots(map, odd.data, open_bots(map)));
    CHECK(dir.read("My Map_goals.gm") == "global _MG = { a = f() };");
    CHECK(open_bots(map).data.nav.points.size() == 4);
    // The other version, and back without the flags that only it can hold.
    OpenedBots newer = open_bots(map);
    use_version(newer.data.nav, 9);
    Waypoint flagged = *newer.data.nav.points[0];
    flagged.flags |= NavFlags{1} << 23;
    newer.data.nav.points[0] = std::make_shared<const Waypoint>(flagged);
    REQUIRE(save_bots(map, newer.data, open_bots(map)));
    OpenedBots kept = open_bots(map);
    CHECK(kept.data.nav.version == 9);
    CHECK(same_ways(kept.data.nav, newer.data.nav));
    use_version(kept.data.nav, 8);
    REQUIRE(save_bots(map, kept.data, open_bots(map)));
    CHECK(open_bots(map).data.nav.version == 8);
    CHECK_FALSE(open_bots(map).data.nav.points[0]->has(NavFlags{1} << 23));
}

TEST_CASE("Waypoints for two rooms", "[bots][generate]") {
    const Made m = generate(rooms());
    CHECK(m.result.notes.empty());
    CHECK(m.result.added >= 4);
    CHECK(m.result.added < 40);
    for (const WaypointPtr& w : m.result.nav.points) {
        CHECK(std::abs(w->position[2] - 24) < 1);
        CHECK(w->generated);
    }
    const auto r = route(m, {64, 64, 24}, {980, 460, 24});
    REQUIRE(r);
    CHECK(r->length < 1300);
    CHECK(flags_on(m, *r) == 0);
    no_errors(m);
    const auto groups = m.graph.islands({});
    CHECK(std::all_of(groups.begin(), groups.end(), [](std::uint32_t g) { return g == 0; }));
}

TEST_CASE("Generated points know crouching, doors, walls, jumps and drops", "[bots][generate]") {
    SECTION("a low passage") {
        const Made m = generate(rooms({}, {}, 56));
        const auto r = route(m, {128, 256, 24}, {900, 256, 24});
        REQUIRE(r);
        CHECK(flags_on(m, *r) & nav::crouch);
        no_errors(m);
    }
    SECTION("too low for anybody") {
        const Made m = generate(rooms({}, {}, 32));
        CHECK_FALSE(route(m, {128, 256, 24}, {900, 256, 24}));
    }
    SECTION("a door") {
        const Made m = generate(rooms({}, entity("\"classname\" \"func_door_rotating\"", brush({512, 192, 0}, {528, 320, 256}))));
        const auto r = route(m, {128, 256, 24}, {900, 256, 24});
        REQUIRE(r);
        CHECK(flags_on(m, *r) & nav::door);
        no_errors(m);
    }
    SECTION("a wall to blow up") {
        const Made m = generate(rooms({}, entity("\"classname\" \"func_explosive\"", brush({512, 192, 0}, {528, 320, 256}))));
        CHECK_FALSE(route(m, {128, 256, 24}, {900, 256, 24}));
        ObjectId wall = 0;
        for (const Entity& e : m.map.entities) wall = e.classname() == "func_explosive" ? e.id : wall;
        const Traveller later{0, false, {wall}};
        const auto r = route(m, {128, 256, 24}, {900, 256, 24}, later);
        REQUIRE(r);
        CHECK(flags_on(m, *r) & nav::block_wall);
        no_errors(m);
    }
    SECTION("a bridge to build") {
        // The second room begins 300 lower, and a bridge leads over it to a platform.
        const std::string platform = brush({784, 0, -300}, {1040, 512, 0});
        const Made m = generate(rooms(platform, entity("\"classname\" \"func_constructible\"\n\"spawnflags\" \"8\"", brush({528, 192, -8}, {784, 320, 0})), 0, -300));
        CHECK_FALSE(route(m, {128, 256, 24}, {1000, 256, 24}));
        ObjectId bridge = 0;
        for (const Entity& e : m.map.entities) bridge = e.classname() == "func_constructible" ? e.id : bridge;
        const auto r = route(m, {128, 256, 24}, {1000, 256, 24}, {0, false, {bridge}});
        REQUIRE(r);
        CHECK(flags_on(m, *r) & nav::block_bridge);
    }
    SECTION("a ledge") {
        const Made m = generate(rooms({}, {}, 0, 40));
        const auto up = route(m, {128, 256, 24}, {900, 256, 64}), down = route(m, {900, 256, 64}, {128, 256, 24});
        REQUIRE(up);
        REQUIRE(down);
        CHECK(flags_on(m, *up) & nav::jump_low);
        no_errors(m);
    }
    SECTION("a drop goes one way") {
        const Made m = generate(rooms({}, {}, 0, 150));
        CHECK_FALSE(route(m, {128, 256, 24}, {900, 256, 174}));
        CHECK(route(m, {900, 256, 174}, {128, 256, 24}));
    }
    SECTION("stairs") {
        std::string steps;
        for (int i = 0; i < 12; ++i) steps += brush({320.0 + i * 16, 192, 0}, {512, 320, 12.5 * (i + 1)});
        const Made m = generate(rooms(steps, {}, 0, 150));
        const auto r = route(m, {128, 256, 24}, {900, 256, 174});
        REQUIRE(r);
        CHECK_FALSE(flags_on(m, *r) & nav::jump_low);
        no_errors(m);
    }
    SECTION("a ladder") {
        const Made m = generate(rooms(brush({504, 224, 0}, {512, 288, 150}, "common/ladder") + brush({512, 192, 0}, {528, 320, 150}), {}, 0, 150));
        const auto r = route(m, {128, 256, 24}, {900, 256, 174});
        REQUIRE(r);
        CHECK(flags_on(m, *r) & nav::climb);
    }
    SECTION("water") {
        const Made m = generate(rooms(brush({0, 0, 0}, {512, 512, 48}, "a/water")));
        const auto p = m.graph.nearest({128, 256, 24}, {});
        REQUIRE(p);
        CHECK(m.graph.point(*p).has(nav::in_water));
        CHECK_FALSE(m.graph.point(*p).has(nav::under_water));
    }
}

TEST_CASE("Generating again keeps points made by hand", "[bots][generate]") {
    Made first = generate(rooms());
    NavMap nav = first.result.nav;
    const WayId mine = add_point(nav, {100, 100, 24});
    change_points(nav, {mine}, [](Waypoint& w) { w.name = "mine"; });
    const Made again = generate(rooms(), nav);
    CHECK(again.result.kept == 1);
    CHECK(again.result.removed == first.result.nav.points.size());
    const Waypoint* kept = find_point(again.result.nav, mine);
    REQUIRE(kept);
    CHECK(kept->name == "mine");
    CHECK(kept->at() == Vec3{100, 100, 24});
    CHECK_FALSE(kept->links.empty()); // the new ones are linked with it
    // Only the left room: the right one keeps its points.
    GenerateOptions left;
    left.area = Aabb{{0, 0, -10}, {500, 512, 200}};
    const Made part = generate(rooms(), again.result.nav, left);
    for (const WaypointPtr& w : again.result.nav.points) {
        if (w->at().x > 500 || w->id == mine) CHECK(find_point(part.result.nav, w->id));
    }
    CHECK(route(part, {64, 64, 24}, {980, 460, 24}));
}

TEST_CASE("The checks find broken waypoints", "[bots][check]") {
    const Made m = generate(rooms({}, entity("\"classname\" \"info_null\"")));
    NavMap nav = m.result.nav;
    const WayId solid = add_point(nav, {8, 8, -8}), left = add_point(nav, {400, 60, 24}), right = add_point(nav, {640, 60, 24}), trap = add_point(nav, {800, 400, 24}), old = add_point(nav, {200, 200, 24});
    set_link(nav, left, right, LinkMode::both);
    set_link(nav, right, trap, LinkMode::one_way);
    change_points(nav, {old}, [](Waypoint& w) { w.flags = nav::bit(35); });
    GoalFile goals;
    goals.goals.push_back(std::make_shared<const BotGoal>(make_goal("CAMP", "far", {5000, 0, 0}, std::nullopt, 6)));
    const auto problems = check_ways(nav, WayGraph(nav, &m.world), {&m.world, &goals, spawn_places(m.map)});
    const auto has = [&](std::string_view text, WayId point) {
        return std::any_of(problems.begin(), problems.end(), [&](const WayProblem& p) { return p.message.find(text) != std::string::npos && p.point == point; });
    };
    CHECK(has("inside something solid", solid));
    CHECK(has("goes through something solid", left));
    CHECK(has("trap", trap));
    CHECK(has("PLANTMINE do nothing", old));
    CHECK(has("no waypoint near the goal CAMP_far", 0));
    BotData data{nav, {}, {}};
    CHECK(convert_old_flags(data) == 1);
    CHECK(data.goals.find("PLANTMINE_" + std::to_string(old)));
    CHECK(find_point(data.nav, old)->flags == 0);
}

TEST_CASE("Only the right team gets through", "[bots][routes]") {
    NavMap nav;
    const WayId a = add_point(nav, {0, 0, 0}), b = add_point(nav, {100, 0, 0}), c = add_point(nav, {200, 0, 0}), d = add_point(nav, {100, 400, 0});
    for (const auto& [x, y] : {std::pair(a, b), {b, c}, {a, d}, {d, c}}) set_link(nav, x, y, LinkMode::both);
    change_points(nav, {b}, [](Waypoint& w) { w.flags = nav::team_only | nav::axis | nav::infiltrator; });
    const WayGraph g(nav, nullptr);
    CHECK(g.route(0, 2, {2, false, {}})->points == std::vector<std::uint32_t>{0, 1, 2});
    CHECK(g.route(0, 2, {4, false, {}})->points == std::vector<std::uint32_t>{0, 3, 2});
    CHECK(g.route(0, 2, {4, true, {}})->points == std::vector<std::uint32_t>{0, 1, 2});
}

TEST_CASE("Ready-made objectives give goals and reactions", "[bots][suggest]") {
    const auto catalogue = Catalogue::load(path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
    REQUIRE(catalogue);
    MapDocument doc(parse(rooms()));
    Graph graph;
    {
        MapEdit e(doc, "x");
        for (const auto& [id, at] : {std::pair("dynamite", Vec3{900, 100, 0}), {"documents", Vec3{900, 400, 0}}}) {
            TemplateOptions o;
            o.id = id;
            o.name = id == std::string("dynamite") ? "Old Wall" : "Plans";
            o.place = at;
            REQUIRE(add_template(o, doc, e, *catalogue, graph));
        }
        e.commit();
    }
    const MapContent& map = doc.content();
    const auto game = game_goals(map);
    const auto of = [&](const std::string& name) { return std::find_if(game.begin(), game.end(), [&](const GameGoal& g) { return g.name == name; }); };
    REQUIRE(of("PLANT_Old_Wall") != game.end());
    CHECK(of("PLANT_Old_Wall")->teams == 4);
    CHECK(std::any_of(game.begin(), game.end(), [](const GameGoal& g) { return g.type == "FLAG" && g.teams == 4; }));
    const NavWorld world = NavWorld::build(map, surface_by_name);
    JobSystem jobs(2);
    const auto made = generate_waypoints(world, map, {}, {}, jobs);
    REQUIRE(made);
    const WayGraph ways(made->nav, &world);
    GoalFile goals;
    const auto offers = suggest_goals(map, game, goals, ways, world);
    const auto count = [&](const std::string& type) { return std::count_if(offers.begin(), offers.end(), [&](const Suggestion& s) { return s.goal.type() == type; }); };
    CHECK(count("CAPPOINT") == 1);
    CHECK(count("DEFEND") >= 1);
    CHECK(count("ATTACK") >= 1);
    for (const Suggestion& s : offers) goals.goals.push_back(std::make_shared<const BotGoal>(s.goal));
    for (const Suggestion& s : suggest_goals(map, game, goals, ways, world)) FAIL_CHECK(s.goal.name);
    for (const WayProblem& p : check_ways(made->nav, ways, {&world, &goals, spawn_places(map)})) CHECK(p.goal.empty());

    auto scripts = ScriptCatalogue::load(fs::path(SPLINE_DATA) / "catalogue");
    REQUIRE(scripts);
    const CompiledGraph compiled = compile_graph(graph, *scripts, GameKind::etlegacy);
    auto said = announcements_of(compiled.script);
    for (Announcement& a : said) a.node = compiled.node_at({a.block, a.handler, static_cast<std::int32_t>(a.action)});
    BotPlan plan;
    plan.reactions = suggest_reactions(game, goals, compiled.script, said, plan);
    REQUIRE(plan.reactions.size() == 1);
    CHECK(plan.reactions[0].node != 0);
    std::vector<std::string> names;
    for (const BotGoalPtr& g : goals.goals) names.push_back(g->name);
    CHECK(check_plan(plan, "", said, names).empty());
    // Another text in the graph: bots would wait for ever.
    for (Announcement& a : said) a.text += "!";
    const auto problems = check_plan(plan, "", said, names);
    REQUIRE(problems.size() == 1);
    CHECK(problems[0].fix == PlanFix::new_text);
    CHECK(problems[0].text == plan.reactions[0].text + "!");
}

// The files of an installed Omni-bot. SPLINE_BOTS is the folder that contains "nav".
TEST_CASE("Real bot files survive", "[bots][real]") {
    const char* folder = std::getenv("SPLINE_BOTS");
    if (!folder) SKIP("Set SPLINE_BOTS to the folder \"et\" of Omni-bot.");
    std::size_t ways = 0, points = 0, goal_files = 0, goals = 0, refused = 0, scripts = 0;
    for (const auto& f : fs::recursive_directory_iterator(path_from_utf8(folder))) {
        if (!f.is_regular_file()) continue;
        const std::string name = path_to_utf8(f.path().filename());
        INFO(name);
        if (name.ends_with(".way")) {
            const auto data = read_file(f.path(), max_way_size);
            REQUIRE(data);
            const auto read = read_way(*data);
            if (!read) FAIL_CHECK(read.error().text());
            if (!read) continue;
            ++ways;
            points += read->nav.points.size();
            for (const int version : {8, 9}) {
                const auto out = write_way(read->nav, version);
                if (!out) FAIL_CHECK(out.error().text());
                if (!out) continue;
                const auto back = read_way(*out);
                REQUIRE(back);
                std::string why;
                CHECK(same_ways(back->nav, read->nav, &why));
                // In its own version every byte is the same, where nothing was repaired.
                if (version == 9 && read->nav.version == 9 && read->notes.empty() && *out != *data) WARN("bytes differ in " << name);
            }
            if (const auto csv = write_way_csv(read->nav)) {
                const auto back = read_way_csv(*csv);
                REQUIRE(back);
                CHECK(same_ways(back->nav, read->nav));
            }
        } else if (name.ends_with("_goals.gm")) {
            const auto data = read_file(f.path(), max_goals_size);
            REQUIRE(data);
            const auto read = read_goals(*data);
            if (!read) {
                ++refused;
                WARN(name << ": " << read.error().text());
                continue;
            }
            ++goal_files;
            goals += read->goals.size();
            if (const std::string same = write_goals(*read); same != *data) {
                const auto at = static_cast<std::size_t>(std::mismatch(same.begin(), same.end(), data->begin(), data->end()).first - same.begin());
                FAIL_CHECK("differs at " << at << " of " << data->size() << ": \"" << same.substr(at, 40) << "\" and \"" << data->substr(at, 40) << "\"");
            }
            GoalFile edited = *read;
            for (BotGoalPtr& g : edited.goals) {
                if (!g->goal) continue;
                BotGoal copy = *g;
                copy.raw.clear();
                g = std::make_shared<const BotGoal>(copy);
            }
            const auto back = read_goals(write_goals(edited));
            REQUIRE(back);
            REQUIRE(back->goals.size() >= read->goals.size());
            for (std::size_t i = 0; i < read->goals.size(); ++i) {
                CHECK(back->goals[i]->name == read->goals[i]->name);
                CHECK(back->goals[i]->fields.size() == read->goals[i]->fields.size());
            }
        } else if (name.ends_with(".gm")) {
            const auto data = read_file(f.path(), max_goals_size);
            REQUIRE(data);
            ++scripts;
            CHECK(update_bot_script(*data, {}) == *data);
        }
    }
    WARN(ways << " waypoint files with " << points << " points, " << goal_files << " goal files with " << goals << " goals, " << refused << " refused, " << scripts << " scripts");
    CHECK(ways > 0);
}
