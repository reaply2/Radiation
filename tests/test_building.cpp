#include "map/building.h"
#include "map/catalogue.h"
#include "map/io.h"
#include "map/scene.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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
