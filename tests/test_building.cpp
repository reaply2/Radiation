#include "map/asset_check.h"
#include "map/building.h"
#include "map/catalogue.h"
#include "map/check.h"
#include "map/io.h"
#include "map/links.h"
#include "map/scene.h"
#include "map/site.h"
#include "map/terrain.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <random>

using namespace spline;
using Catch::Approx;

namespace {

struct Site {
    MapDocument map;
    Catalogue catalogue;
    Surfaces surfaces{"test/wall", "test/floor", "test/ceiling"};

    Site() {
        auto loaded = Catalogue::load(std::filesystem::path(SPLINE_TEST_DATA) / "../../data/catalogue/entities.json");
        REQUIRE(loaded);
        catalogue = std::move(*loaded);
    }
    template <class Function>
    auto run(const Function& change) {
        MapEdit edit(map, "Test");
        auto result = change(edit);
        if (!result) FAIL(result.error().text());
        edit.commit();
        return result;
    }
    template <class Function>
    void act(const Function& change) { static_cast<void>(run(change)); }
    std::vector<ObjectId> room(Aabb box) {
        return *run([&](MapEdit& e) { return add_shape(map, e, {.kind = ShapeKind::room, .box = box}, surfaces); });
    }
    std::vector<ObjectId> all() const {
        std::vector<ObjectId> ids;
        for (const Entity& e : map.content().entities) ids.push_back(e.id);
        return ids;
    }
    // Is this point inside a solid?
    bool solid(Vec3 p) const {
        for (const Entity& e : map.content().entities) {
            for (const PrimitivePtr& part : e.primitives) {
                bool in = true;
                for (const Face& f : part->brush()->faces) in &= f.plane().distance_to(p) < 0;
                if (in) return true;
            }
        }
        return false;
    }
    void check() const {
        for (const Entity& e : map.content().entities) {
            for (const PrimitivePtr& p : e.primitives) CHECK(build_shape(*p->brush()).problem == BrushProblem::none);
        }
        const auto again = parse_map(write_map(map.content()));
        REQUIRE(again);
        std::string why;
        CHECK(same_meaning(map.content(), again->map, &why));
        INFO(why);
    }
};

} // namespace

TEST_CASE("The entity list knows the classes of both games", "[map][catalogue]") {
    Site s;
    const EntityClass* spawn = s.catalogue.find("TEAM_ctf_bluespawn");
    REQUIRE(spawn);
    CHECK(spawn->box.max.z == 32);
    CHECK_FALSE(spawn->brush);
    // G_team.c checks bit 2 for an active spawn point.
    REQUIRE(spawn->flags.size() == 2);
    CHECK(spawn->flags[1] == "STARTACTIVE");
    CHECK(s.catalogue.find("func_door")->brush);
    CHECK(s.catalogue.find("func_door")->key("speed"));
    CHECK(s.catalogue.find("func_button")->flags[3] == "TOUCH");
    CHECK(s.catalogue.find("func_fakebrush")->in(GameKind::etlegacy));
    CHECK_FALSE(s.catalogue.find("func_fakebrush")->in(GameKind::et260b));
    CHECK_FALSE(s.catalogue.find("no_such_thing"));
    CHECK_FALSE(Catalogue::parse("{"));
    CHECK_FALSE(Catalogue::parse(R"({"entities":{"a":{"color":"red"}}})"));
}

TEST_CASE("Rooms are closed groups, and doors go through both walls", "[map][building]") {
    Site s;
    const auto a = s.room({{0, 0, 0}, {256, 256, 128}});
    s.room({{288, 0, 0}, {512, 256, 128}});
    REQUIRE(a.size() == 1);
    const Entity& group = s.map.content().entities[1];
    CHECK(group.classname() == "func_group");
    CHECK(group.id == a[0]);
    CHECK_FALSE(s.solid({128, 128, 64}));
    CHECK(s.solid({264, 128, 40}));
    CHECK(s.solid({280, 128, 40}));
    const std::vector<ObjectId> all = s.all();
    const auto near = primitives_of(s.map.content(), s.map, all);
    const double depth = wall_thickness(s.map, near, {256, 128, 40}, {1, 0, 0});
    CHECK(depth == Approx(32));
    CHECK(wall_thickness(s.map, near, {128, 128, 40}, {1, 0, 0}) == 0);
    const Brush hole = make_box({256, 96, 0}, {256 + depth, 160, 112}, 0);
    const auto changed = s.run([&](MapEdit& e) { return carve(s.map, e, std::span(&hole, 1), near); });
    CHECK(*changed == 2);
    CHECK_FALSE(s.solid({264, 128, 40}));
    CHECK_FALSE(s.solid({280, 128, 40}));
    CHECK(s.solid({264, 128, 120}));
    CHECK(s.solid({264, 40, 40}));
    // The new sides look like the wall, not like its hidden outside.
    for (const PrimitivePtr& p : s.map.content().entities[1].primitives) {
        for (const Face& f : p->brush()->faces) {
            const Plane plane = f.plane();
            if (plane.normal == Vec3{0, 1, 0} && plane.dist == 96) CHECK(s.map.content().shaders.name(f.shader) == "test/wall");
        }
    }
    s.check();

    SECTION("a room with a door grows without thicker walls") {
        s.act([&](MapEdit& e) { return resize(s.map, e, a, 0, false, -64, true); });
        CHECK(s.solid({-72, 128, 64}));
        CHECK_FALSE(s.solid({-60, 128, 64}));
        CHECK_FALSE(s.solid({264, 128, 40}));
        s.act([&](MapEdit& e) { return resize(s.map, e, a, 2, true, 64, true); });
        CHECK(s.solid({128, 128, 200}));
        CHECK_FALSE(s.solid({128, 128, 180}));
        s.check();
    }
    SECTION("one undo closes the door") {
        s.map.history().undo();
        CHECK(s.solid({264, 128, 40}));
    }
}

TEST_CASE("Blocks scale, split, join and become hollow", "[map][building]") {
    Site s;
    const auto block = *s.run([&](MapEdit& e) { return add_shape(s.map, e, {.box = {{0, 0, 0}, {128, 64, 64}}}, s.surfaces); });
    s.act([&](MapEdit& e) { return resize(s.map, e, block, 0, true, 64, true); });
    CHECK(bounds_of(s.map, block).max.x == Approx(192));
    MapEdit too_small(s.map, "Test");
    CHECK_FALSE(resize(s.map, too_small, block, 0, true, -192, true));
    const auto parts = *s.run([&](MapEdit& e) { return split(s.map, e, block, {{1, 0, 0}, 64}, Keep::both); });
    REQUIRE(parts.size() == 2);
    const ObjectId one = *s.run([&](MapEdit& e) { return join(s.map, e, parts); });
    CHECK(s.map.content().entities[0].primitives.size() == 1);
    CHECK(bounds_of(s.map, std::vector{one}).max.x == Approx(192));
    const auto kept = *s.run([&](MapEdit& e) { return split(s.map, e, std::vector{one}, {{1, 0, 0}, 128}, Keep::back); });
    CHECK(bounds_of(s.map, kept).max.x == Approx(128));
    MapEdit missed(s.map, "Test");
    CHECK_FALSE(split(s.map, missed, kept, {{1, 0, 0}, 500}, Keep::both));
    const auto shell = *s.run([&](MapEdit& e) { return hollow_out(s.map, e, kept, 8); });
    CHECK_FALSE(s.solid({64, 32, 32}));
    CHECK(s.solid({4, 32, 32}));
    CHECK(shell.size() == 1);
    s.check();
}

TEST_CASE("Brushes become entities and go back to the world", "[map][building]") {
    Site s;
    const auto block = *s.run([&](MapEdit& e) { return add_shape(s.map, e, {.box = {{0, 0, 0}, {8, 64, 96}}}, s.surfaces); });
    const ObjectId door = *s.run([&](MapEdit& e) { return make_entity(s.map, e, block, "func_door"); });
    REQUIRE(s.map.content().entities.size() == 2);
    CHECK(s.map.content().entities[1].primitives.size() == 1);
    s.act([&](MapEdit& e) { return make_entity(s.map, e, std::vector{door}, "func_static"); });
    CHECK(s.map.content().entities[1].classname() == "func_static");
    const ObjectId light = *s.run([&](MapEdit& e) { return add_point_entity(e, s.catalogue, "light", {0, 0, 40}); });
    s.act([&](MapEdit& e) { return connect(s.map, e, light, door); });
    CHECK(*s.map.content().entities[2].find("target") == *s.map.content().entities[1].find("targetname"));
    s.act([&](MapEdit& e) { return set_detail(e, std::vector{door}, true); });
    CHECK(count_objects(s.map.content()).detail_brushes == 1);
    s.act([&](MapEdit& e) { return make_entity(s.map, e, std::vector{door}, "worldspawn"); });
    CHECK(s.map.content().entities.size() == 2);
    CHECK(s.map.content().entities[0].primitives.size() == 1);
    MapEdit wrong(s.map, "Test");
    CHECK_FALSE(add_point_entity(wrong, s.catalogue, "func_door", {}));
    CHECK_FALSE(make_entity(s.map, wrong, std::vector{light}, "func_door"));
}

TEST_CASE("The ground does not become a wall, and comes back when it did", "[map][building][ground]") {
    Site s;
    TerrainSpec spec;
    spec.texture = "stone/ground";
    spec.sky = "";
    const auto made = s.run([&](MapEdit& e) { return add_terrain(s.map, e, spec); });
    REQUIRE(made);
    const ObjectId ground = (*made)[0];
    {
        MapEdit refused(s.map, "refused"); // taken back at the end
        CHECK_FALSE(make_entity(s.map, refused, std::vector{ground}, "func_explosive"));
    }
    // As earlier versions left it.
    const std::size_t parts = s.map.content().entities[s.map.locate(ground).entity].primitives.size();
    ObjectId area = 0;
    s.act([&](MapEdit& e) -> Status {
        static_cast<void>(e.set_key(ground, "classname", "func_explosive"));
        static_cast<void>(e.set_key(ground, "targetname", "wall"));
        ShapeSpec box;
        box.box = {{-64, -64, -300}, {1100, 1100, 100}};
        const auto shape = add_shape(s.map, e, box, {"common/trigger", "", ""});
        const auto trigger = make_entity(s.map, e, *shape, "trigger_objective_info");
        area = *trigger;
        return e.set_key(area, "target", "wall");
    });
    const auto asked = [&] {
        for (const auto& p : check_map(s.map.content(), {}, &s.catalogue)) if (p.fix == Fix::free_ground) return p.object;
        return ObjectId{0};
    };
    REQUIRE(asked() == ground);
    s.act([&](MapEdit& e) { return apply_fix(e, ground, Fix::free_ground, "stone/wall"); });
    CHECK(asked() == 0);
    const auto& all = s.map.content().entities;
    const Entity& wall = all[s.map.locate(ground).entity];
    CHECK(*wall.find("targetname") == "wall");
    REQUIRE(wall.primitives.size() == 1);
    const std::vector one{ground}, two{area};
    CHECK(bounds_of(s.map, one).min.z == 0);
    CHECK(bounds_of(s.map, one).size() == Vec3{16, 128, 128});
    CHECK(bounds_of(s.map, two).size() == Vec3{144, 256, 160});
    const auto back = std::find_if(all.begin(), all.end(), [](const Entity& e) { return is_terrain(e); });
    REQUIRE(back != all.end());
    CHECK(back->classname() == "func_group");
    CHECK(back->primitives.size() == parts);
}

TEST_CASE("Things made of sky or hidden sides are found and get a texture", "[map][building]") {
    Site s;
    ShaderIndex shaders; // without scripts, only names count
    const auto thing = [&](const char* classname, const char* texture) {
        ObjectId id = 0;
        s.act([&](MapEdit& e) -> Status {
            ShapeSpec spec;
            spec.box = {{0, 0, 0}, {64, 64, 64}};
            const auto shape = add_shape(s.map, e, spec, {texture, texture, texture});
            id = *make_entity(s.map, e, *shape, classname);
            return {};
        });
        return id;
    };
    const ObjectId bad = thing("func_explosive", "common/caulk");
    thing("func_static", "common/clip");
    thing("trigger_multiple", "common/trigger");
    thing("func_static", "stone/wall");
    const auto found = find_unseen(s.map.content(), shaders);
    REQUIRE(found.size() == 1);
    CHECK(found[0].object == bad);
    s.act([&](MapEdit& e) { return apply_fix(e, bad, found[0].fix, "stone/wall"); });
    CHECK(find_unseen(s.map.content(), shaders).empty());
}

TEST_CASE("A map needs a view for spectators and for the end", "[map][building]") {
    Site s;
    const ObjectId spawn = *s.run([&](MapEdit& e) { return add_point_entity(e, s.catalogue, "team_CTF_bluespawn", {8, 16, 32}, 90); });
    const auto asked = [&] {
        for (const auto& p : check_map(s.map.content(), {}, &s.catalogue)) if (p.fix == Fix::add_view) return p.object;
        return ObjectId{0};
    };
    CHECK(asked() == spawn);
    s.act([&](MapEdit& e) { return apply_fix(e, spawn, Fix::add_view); });
    CHECK(has_view(s.map.content()));
    CHECK(asked() == 0);
    const Entity& view = s.map.content().entities.back();
    CHECK(*view.find("origin") == "8 16 72");
    CHECK(*view.find("angle") == "90");
    CHECK(*view.find("spawnflags") == "3");
    // One without teams is not looked at when a round ends.
    s.act([&](MapEdit& e) { return e.set_key(view.id, "spawnflags", "0"); });
    CHECK_FALSE(has_view(s.map.content()));
}

TEST_CASE("The ready room has light and active spawn points for both teams", "[map][building]") {
    Site s;
    s.act([&](MapEdit& e) { return add_ready_room(s.map, e, s.catalogue, s.surfaces); });
    int axis = 0, allies = 0, lights = 0;
    for (const Entity& e : s.map.content().entities) {
        axis += e.classname() == "team_CTF_redspawn" && *e.find("spawnflags") == "2";
        allies += e.classname() == "team_CTF_bluespawn" && *e.find("spawnflags") == "2";
        lights += e.classname() == "light";
        Vec3 at;
        if (const std::string* origin = e.find("origin"); origin && parse_vector(*origin, at)) CHECK_FALSE(s.solid(at));
    }
    CHECK(has_view(s.map.content()));
    CHECK(axis == 3);
    CHECK(allies == 3);
    CHECK(lights == 2);
    s.check();
}

TEST_CASE("Curves come with caps", "[map][building]") {
    Site s;
    const auto pipe = *s.run([&](MapEdit& e) { return add_curve(s.map, e, CurveKind::pipe, {{0, 0, 0}, {128, 128, 128}}, Heading::east, "test/wall", true); });
    REQUIRE(pipe.size() == 1);
    CHECK(s.map.content().entities[1].primitives.size() > 1);
    MapEdit flat(s.map, "Test");
    CHECK_FALSE(add_curve(s.map, flat, CurveKind::pipe, {{0, 0, 0}, {0, 128, 128}}, Heading::east, "", false));
}

TEST_CASE("Any mix of building steps gives valid brushes and can be undone", "[map][building]") {
    for (const unsigned seed : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u}) {
        std::mt19937 random(seed);
        const auto pick = [&](int low, int high) { return low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1)); };
        const auto grid = [&](int low, int high) { return pick(low, high) * 8.0; };
        Site s;
        const std::string empty = write_map(s.map.content());
        std::vector<std::string> states;
        int worked = 0;
        for (int i = 0; i < 60; ++i) {
            const MapContent& map = s.map.content();
            std::vector<ObjectId> ids;
            for (int k = 0; k < 2; ++k) {
                const Entity& entity = map.entities[static_cast<std::size_t>(pick(0, static_cast<int>(map.entities.size()) - 1))];
                if (entity.id != map.entities[0].id && pick(0, 1)) ids.push_back(entity.id);
                else if (!entity.primitives.empty()) ids.push_back(entity.primitives[static_cast<std::size_t>(pick(0, static_cast<int>(entity.primitives.size()) - 1))]->id);
            }
            if (ids.size() == 2 && ids[0] == ids[1]) ids.pop_back();
            const Vec3 low{grid(-20, 20), grid(-20, 20), grid(-10, 10)};
            const Aabb box{low, low + Vec3{grid(1, 40), grid(1, 40), grid(1, 24)}};
            const std::string before = write_map(map);
            std::optional<MapEdit> running;
            MapEdit& edit = running.emplace(s.map, "Step");
            Status done;
            const int what = ids.empty() ? 0 : pick(0, 9);
            if (what <= 1) {
                ShapeSpec spec;
                spec.kind = static_cast<ShapeKind>(pick(0, 6));
                spec.box = box;
                spec.heading = static_cast<Heading>(pick(0, 3));
                spec.sides = pick(3, 24);
                if (auto r = add_shape(s.map, edit, spec, s.surfaces); !r) done = r.error();
            } else if (what == 2) {
                const Brush hole = make_box(box.min, box.max, 0);
                if (auto r = carve(s.map, edit, std::span(&hole, 1), ids); !r) done = r.error();
            } else if (what == 3) {
                if (auto r = split(s.map, edit, ids, {normalized({grid(-3, 3), grid(-3, 3), 4}), grid(-20, 20)}, static_cast<Keep>(pick(0, 2))); !r) done = r.error();
            } else if (what == 4) {
                done = resize(s.map, edit, ids, pick(0, 2), pick(0, 1) != 0, grid(-10, 10), true);
            } else if (what == 5) {
                if (auto r = hollow_out(s.map, edit, ids, grid(1, 3)); !r) done = r.error();
            } else if (what == 6) {
                if (auto r = join(s.map, edit, ids); !r) done = r.error();
            } else if (what == 7) {
                done = edit.transform(ids, Transform::rotate({0, 0, 1}, 15.0 * pick(0, 23), box.center()), true);
            } else if (what == 8) {
                if (auto r = make_entity(s.map, edit, ids, pick(0, 1) ? "func_door" : "worldspawn"); !r) done = r.error();
            } else {
                done = edit.transform(ids, Transform::scale({-1, 1, 1}, box.center()), true);
            }
            INFO("seed " << seed << ", step " << i << ", kind " << what);
            if (!done) {
                running.reset();
                REQUIRE(write_map(s.map.content()) == before);
                continue;
            }
            ++worked;
            edit.commit();
            for (const Entity& entity : s.map.content().entities) {
                for (const PrimitivePtr& p : entity.primitives) {
                    if (p->brush()) REQUIRE(build_shape(*p->brush()).usable());
                }
            }
        }
        CHECK(worked > 20);
        const std::string last = write_map(s.map.content());
        CHECK(parse_map(last));
        while (s.map.history().undo()) {}
        CHECK(write_map(s.map.content()) == empty);
        while (s.map.history().redo()) {}
        CHECK(write_map(s.map.content()) == last);
    }
}

TEST_CASE("Damaged catalogues are refused", "[map][building]") {
    const std::string good = R"({"entities":{"a":{"text":"x","color":[1,0,0],"box":[0,0,0,1,1,1],"brush":true,"flags":["A",""],"keys":[["k","t"]],"profiles":["et260b"]}}})";
    REQUIRE(Catalogue::parse(good));
    std::mt19937 random(7);
    for (int i = 0; i < 3000; ++i) {
        std::string text = good;
        for (int k = 0; k < 3; ++k) text[random() % text.size()] = R"({}[]",:0aZ)"[random() % 11];
        static_cast<void>(Catalogue::parse(text)); // must not crash
    }
}

TEST_CASE("Links and paths are found the way the game does it", "[map][building]") {
    const auto parsed = parse_map(R"({
"classname" "worldspawn"
}
{
"classname" "info_train_spline_main"
"targetname" "a"
"target" "B"
"control" "c1"
"control2" "c2"
"origin" "0 0 0"
}
{
"classname" "info_train_spline_main"
"targetname" "b"
"origin" "300 0 0"
}
{
"classname" "info_train_spline_control"
"targetname" "c1"
"origin" "100 100 0"
}
{
"classname" "info_train_spline_control"
"targetname" "c2"
"origin" "200 100 0"
}
{
"classname" "trigger_multiple"
"target" "a"
}
{
"classname" "trigger_once"
"target" "nobody"
}
)");
    REQUIRE(parsed);
    const auto links = find_links(parsed->map);
    REQUIRE(links.size() == 4);
    const auto path = std::find_if(links.begin(), links.end(), [](const EntityLink& l) { return l.kind == EntityLink::Kind::path; });
    REQUIRE(path != links.end());
    REQUIRE(path->controls.size() == 2);
    // A cubic Bezier curve: 1/8 a + 3/8 c1 + 3/8 c2 + 1/8 b.
    const Vec3 half = path_point({0, 0, 0}, path->controls, {300, 0, 0}, 0.5);
    CHECK(half.x == Approx(150));
    CHECK(half.y == Approx(75));
    CHECK(path_point({0, 0, 0}, path->controls, {300, 0, 0}, 1).x == Approx(300));
}

TEST_CASE("Spawn points tell where the player will look", "[entities]") {
    const auto parsed = parse_map("{\n\"classname\" \"worldspawn\"\n}\n"
                                  "{\n\"classname\" \"info_null\"\n\"targetname\" \"Flag\"\n\"origin\" \"0 200 0\"\n}\n"
                                  "{\n\"classname\" \"team_CTF_bluespawn\"\n\"origin\" \"0 0 0\"\n\"angle\" \"90\"\n}\n"
                                  "{\n\"classname\" \"team_CTF_redspawn\"\n\"origin\" \"0 0 0\"\n\"angle\" \"90\"\n\"angles\" \"0 180 0\"\n}\n"
                                  "{\n\"classname\" \"team_CTF_redspawn\"\n\"origin\" \"0 0 0\"\n\"target\" \"flag\"\n}\n"
                                  "{\n\"classname\" \"team_CTF_redspawn\"\n\"origin\" \"0 0 0\"\n\"target\" \"late\"\n}\n"
                                  "{\n\"classname\" \"info_null\"\n\"targetname\" \"late\"\n\"origin\" \"0 200 0\"\n}\n");
    REQUIRE(parsed);
    const auto f = find_facings(parsed->map);
    REQUIRE(f.size() == 4);
    CHECK(f[0].entity == 2);
    CHECK(f[0].direction.y == Approx(1));
    CHECK(f[1].direction.x == Approx(-1)); // the later key counts
    CHECK(f[2].direction.y == Approx(1));
    CHECK(f[3].direction.x == Approx(1)); // the game does not know the target yet
}

TEST_CASE("Engineers can build something else, and the crates move with their area", "[map][building][site]") {
    Site s;
    const auto block = [&](Vec3 at, const char* texture) {
        ShapeSpec spec;
        spec.box = {at, at + Vec3{128, 64, 16}};
        return (*s.run([&](MapEdit& e) { return add_shape(s.map, e, spec, {texture, texture, texture}); }))[0];
    };
    const auto entity = [&](const char* classname, std::vector<ObjectId> parts, std::vector<std::pair<const char*, const char*>> keys) {
        ObjectId id = 0;
        s.act([&](MapEdit& e) -> Status {
            id = parts.empty() ? *e.add_entity(classname) : *make_entity(s.map, e, parts, classname);
            for (const auto& [k, v] : keys) if (auto st = e.set_key(id, k, v); !st) return st;
            return {};
        });
        return id;
    };
    const ObjectId bridge = entity("func_constructible", {block({0, 0, 0}, "stone/old")}, {{"targetname", "bridge"}, {"spawnflags", "8"}});
    const ObjectId area = entity("trigger_objective_info", {block({-64, -64, 0}, "common/trigger")}, {{"targetname", "bridge_area"}, {"target", "bridge"}});
    const ObjectId marker = entity("misc_constructiblemarker", {block({300, 0, 0}, "common/clip")}, {{"targetname", "bridge_materials"}, {"target", "bridge_area"}});
    const ObjectId crates = entity("misc_gamemodel", {}, {{"targetname", "bridge_materials"}, {"origin", "364 32 4"}});
    for (const ObjectId id : {bridge, area, marker, crates}) {
        const auto site = building_site(s.map, id);
        REQUIRE(site);
        CHECK(site->built == bridge);
        CHECK(site->area == area);
        CHECK(site->crates.size() == 2);
        CHECK_FALSE(can_be_built(s.map, id));
    }
    const auto outside = [&]() -> ObjectId {
        for (const auto& p : check_map(s.map.content(), {}, &s.catalogue)) if (p.fix == Fix::fit_area) return p.object;
        return 0;
    };
    CHECK(outside() == marker);
    s.act([&](MapEdit& e) { return apply_fix(e, marker, Fix::fit_area); });
    CHECK(outside() == 0);
    CHECK(s.map.content().entities[s.map.locate(area).entity].primitives.size() == 2);
    s.act([&](MapEdit& e) { return move_crates(s.map, e, *building_site(s.map, area), {1000, 500, 32}); });
    CHECK(outside() == 0);
    const std::vector one{marker};
    CHECK(bounds_of(s.map, one).min == Vec3{936, 468, 32});
    CHECK(*s.map.content().entities[s.map.locate(crates).entity].find("origin") == "1000 500 36");

    // A model takes the place of the bridge, which becomes a part of the world.
    const ObjectId tower = entity("misc_model", {}, {{"origin", "2000 0 0"}, {"model", "models/tower.md3"}});
    CHECK(can_be_built(s.map, tower));
    const std::vector things{tower};
    s.act([&](MapEdit& e) { return build_instead(s.map, e, *building_site(s.map, area), things); });
    const auto site = building_site(s.map, tower);
    REQUIRE(site);
    CHECK(site->area == area);
    const Entity& built = s.map.content().entities[s.map.locate(site->built).entity];
    CHECK(*built.find("spawnflags") == "8");
    CHECK(built.primitives.size() == 1);
    CHECK(s.map.content().entities[0].primitives.size() == 1);
    CHECK(outside() == 0);
    // And a block again. The brush that was inside the model goes away.
    const std::vector blocks{block({0, 900, 0}, "stone/new")};
    s.act([&](MapEdit& e) { return build_instead(s.map, e, *building_site(s.map, area), blocks); });
    CHECK_FALSE(s.map.content().entities[s.map.locate(tower).entity].find("target"));
    CHECK(s.map.content().entities[0].primitives.size() == 1);
    MapEdit again(s.map, "Wrong");
    CHECK_FALSE(build_instead(s.map, again, *building_site(s.map, area), one));
}

TEST_CASE("Repeat makes rows, stairs and circles", "[map][building]") {
    Site s;
    ShapeSpec spec;
    spec.box = {{0, 0, 0}, {16, 16, 64}};
    const auto post = *s.run([&](MapEdit& e) { return add_shape(s.map, e, spec, s.surfaces); });
    s.act([&](MapEdit& e) { return repeat_objects(s.map, e, post, {.count = 4, .offset = {64, 0, 8}}, true); });
    CHECK(s.map.content().entities[0].primitives.size() == 4);
    CHECK(s.solid({200, 8, 80}));
    s.act([&](MapEdit& e) { return repeat_objects(s.map, e, post, {.count = 4, .circle = true, .radius = 100}, true); });
    CHECK(s.map.content().entities[0].primitives.size() == 7);
    CHECK(s.solid({-192, 8, 32}));
    CHECK(s.solid({-92, 108, 32}));
    s.check();
}
