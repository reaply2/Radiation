// Things that the editor makes in one step.
#include "core/platform.h"
#include "map/breakable.h"
#include "map/everyday.h"
#include "map/check.h"
#include "map/io.h"
#include "map/landform.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <set>

using namespace spline;
using Catch::Approx;

namespace {

double solid_volume(const MapContent& map, const char* classname = nullptr) {
    double sum = 0;
    for (const Entity& e : map.entities) {
        if (classname && e.classname() != classname) continue;
        for (const PrimitivePtr& p : e.primitives) if (p && p->brush()) sum += volume(build_shape(*p->brush()));
    }
    return sum;
}
const Entity* first(const MapContent& map, std::string_view classname) {
    for (const Entity& e : map.entities) if (e.classname() == classname) return &e;
    return nullptr;
}
bool inside(const Entity& e, Vec3 p) {
    return std::any_of(e.primitives.begin(), e.primitives.end(), [&](const PrimitivePtr& part) {
        return part && part->brush() && std::all_of(part->brush()->faces.begin(), part->brush()->faces.end(), [&](const Face& f) { return f.plane().distance_to(p) < 0; });
    });
}
ObjectId block(MapDocument& map, Aabb box, const char* texture = "test/brick") {
    MapEdit e(map, "Block");
    const auto id = e.add_primitive(map.content().entities[0].id, make_box(box.min, box.max, e.shader(texture)));
    REQUIRE(id);
    e.commit();
    return *id;
}

} // namespace

TEST_CASE("A ragged hole takes a part of a wall and leaves the rest", "[make][break]") {
    for (unsigned seed = 1; seed <= 40; ++seed) {
        MapDocument map;
        const Aabb box = seed % 3 == 0 ? Aabb{{0, 0, 0}, {16, 384, 192}} : seed % 3 == 1 ? Aabb{{0, 0, 64}, {384, 24, 256}} : Aabb{{0, 0, 0}, {512, 512, 16}};
        const ObjectId wall = block(map, box);
        const double before = solid_volume(map.content());
        BreakSpec spec;
        spec.hole = true, spec.rubble = true, spec.by = BreakBy::dynamite, spec.stuff = BreakStuff::brick, spec.seed = seed;
        MapEdit e(map, "Break");
        const auto made = make_breakable(map, e, std::span(&wall, 1), spec);
        INFO("seed " << seed);
        REQUIRE(made);
        e.commit();
        const Entity* gone = first(map.content(), "func_explosive");
        REQUIRE(gone);
        CHECK(*gone->find("type") == "brick");
        CHECK(*gone->find("constructible_weaponclass") == "3");
        CHECK(solid_volume(map.content(), "worldspawn") + solid_volume(map.content(), "func_explosive") == Approx(before).epsilon(0.001));
        CHECK(solid_volume(map.content(), "func_explosive") > 0.02 * before);
        CHECK(solid_volume(map.content(), "worldspawn") > 0.3 * before);
        if (seed % 3 != 2) {
            // A player can walk through, because it reaches the floor.
            const Vec3 foot{(box.min.x + box.max.x) / 2, (box.min.y + box.max.y) / 2, box.min.z + 2};
            CHECK(inside(*gone, foot));
            const Entity* rubble = first(map.content(), "func_static");
            REQUIRE(rubble);
            CHECK(*rubble->find("spawnflags") == "1");
            CHECK(*rubble->find("targetname") == *gone->find("target"));
            for (const PrimitivePtr& p : rubble->primitives) CHECK(bounds_of(*p).max.z <= box.min.z + 16);
        }
        for (const Entity& entity : map.content().entities) for (const PrimitivePtr& p : entity.primitives) CHECK(build_shape(*p->brush()).usable());
        for (const MapProblem& p : check_map(map.content())) CHECK(p.severity != Severity::error);
        while (map.history().can_undo()) map.history().undo();
        CHECK(first(map.content(), "func_explosive") == nullptr);
    }
}

TEST_CASE("A whole thing breaks, and what cannot break says so", "[make][break]") {
    MapDocument map;
    const ObjectId glass = block(map, {{0, 0, 0}, {4, 64, 64}}, "test/window_glass");
    const BreakSpec spec = usual_break("test/window_glass");
    CHECK(spec.stuff == BreakStuff::glass);
    CHECK_FALSE(spec.hole);
    MapEdit e(map, "Break");
    const auto made = make_breakable(map, e, std::span(&glass, 1), spec);
    REQUIRE(made);
    CHECK(map.content().entities[0].primitives.empty());
    CHECK(*first(map.content(), "func_explosive")->find("health") == "5");
    CHECK(first(map.content(), "func_explosive")->find("constructible_weaponclass") == nullptr);
    CHECK_FALSE(make_breakable(map, e, std::span(&made->broken, 1), spec)); // already one
    const ObjectId world = map.content().entities[0].id;
    CHECK_FALSE(make_breakable(map, e, std::span(&world, 1), spec));
    CHECK_FALSE(make_breakable(map, e, {}, spec));
}

TEST_CASE("Every kind of landscape has level bases, a way between them and steep edges", "[make][land]") {
    for (const LandKind kind : {LandKind::hills, LandKind::valley, LandKind::mountains, LandKind::dunes, LandKind::coast, LandKind::islands}) {
        for (unsigned seed = 1; seed <= 3; ++seed) {
            INFO(to_string(kind) << " " << seed);
            LandSpec s;
            s.kind = kind, s.seed = seed, s.middle = {512, -256, 64}, s.width = s.depth = 6144;
            s.ground = "t/grass", s.steep = "t/rock", s.low = "t/sand", s.path = "t/dirt", s.sky = "t/sky", s.water = "t/water";
            s.plants = {{"models/spline/oak_1.md3", 200}, {"models/spline/rock_1.md3", 90, LandPlant::Place::rocky}};
            MapDocument map;
            MapEdit e(map, "Land");
            const auto made = make_landscape(map, e, s);
            REQUIRE(made);
            e.commit();
            const GroundHeight ground(map.content());
            CHECK(made->bases[0].z == Approx(64).margin(1.1));
            for (const Vec3 base : made->bases) {
                for (const Vec3 off : {Vec3{0, 0, 0}, Vec3{160, 0, 0}, Vec3{0, 160, 0}, Vec3{-160, -100, 0}}) CHECK(ground.at(base.x + off.x, base.y + off.y).value_or(1e9) == Approx(base.z).margin(6));
                if (made->wet) CHECK(base.z > made->water_level + 8);
            }
            // Walk along the way: never steeper than the game lets players climb.
            double worst = 0, last = ground.at(made->bases[0].x, made->bases[0].y).value();
            for (double x = made->bases[0].x; x < made->bases[1].x; x += 64) {
                double best = 1e9, z = 0;
                for (double y = -3300; y < 2800; y += 32) if (const auto h = ground.at(x, y); h && std::abs(*h - last) < best) best = std::abs(*h - last), z = *h;
                worst = std::max(worst, best), last = z;
            }
            CHECK(worst < 60);
            // The edges are high.
            for (double t = -3000; t < 3000; t += 200) CHECK(ground.at(512 + t, -256 + 3070).value_or(-1e9) > 300);
            std::size_t models = 0;
            for (const Entity& entity : map.content().entities) models += entity.classname() == "misc_model";
            CHECK(models == made->plants);
            CHECK(models > 20);
            CHECK(models <= max_land_plants);
            for (const MapProblem& p : check_map(map.content())) CHECK(p.severity != Severity::error);
            // The same numbers give the same land.
            CHECK(land_heights(s, 49, 49) == land_heights(s, 49, 49));
        }
    }
}

TEST_CASE("Heights go into a picture and come back", "[make][land]") {
    LandSpec s;
    s.ground = "t/grass", s.closed = false, s.way = false, s.width = 4096, s.depth = 2048, s.relief = 400;
    MapDocument map;
    MapEdit e(map, "Land");
    REQUIRE(make_landscape(map, e, s));
    double low = 0, high = 0;
    const auto picture = ground_picture(map.content(), 129, low, high);
    REQUIRE(picture);
    CHECK(picture->width == 129);
    CHECK(picture->height == 65);
    MapDocument other;
    MapEdit f(other, "Land");
    s.picture = *picture, s.relief = high - low;
    REQUIRE(make_landscape(other, f, s));
    const GroundHeight a(map.content()), b(other.content());
    double worst = 0;
    for (double x = -1900; x < 1900; x += 190) for (double y = -900; y < 900; y += 90) worst = std::max(worst, std::abs(*a.at(x, y) - *b.at(x, y)));
    CHECK(worst < 48);
}

TEST_CASE("The ground becomes level below a building", "[make][land]") {
    LandSpec s;
    s.ground = "t/grass";
    MapDocument map;
    {
        MapEdit e(map, "Land");
        REQUIRE(make_landscape(map, e, s));
        e.commit();
    }
    const ObjectId house = block(map, {{-256, 1200, 300}, {256, 1700, 600}});
    MapEdit e(map, "Fit");
    REQUIRE(fit_ground(map, e, std::span(&house, 1), 256));
    const GroundHeight ground(map.content());
    for (double x = -256; x <= 256; x += 64) for (double y = 1200; y <= 1700; y += 50) CHECK(*ground.at(x, y) == Approx(300).margin(0.2));
    CHECK_FALSE(fit_ground(map, e, {}, 256));
}

// ---- Everyday tools

namespace {
struct Small {
    MapDocument map;
    ObjectId box(Aabb at, const char* texture, bool commit = true) {
        MapEdit e(map, "box");
        ShapeSpec s;
        s.box = at;
        const auto made = add_shape(map, e, s, {texture, texture, texture});
        REQUIRE(made);
        if (commit) e.commit();
        return made->front();
    }
    const Brush& brush(ObjectId id) const {
        const auto at = map.locate(id);
        REQUIRE(at.is_primitive());
        return *map.content().entities[at.entity].primitives[at.primitive]->brush();
    }
    const Entity& entity(ObjectId id) const { return map.content().entities[map.locate(id).entity]; }
};
} // namespace

TEST_CASE("Textures and values are found and replaced everywhere", "[make][replace]") {
    Small s;
    const ObjectId a = s.box({{0, 0, 0}, {64, 64, 64}}, "town/Brick_old"), b = s.box({{128, 0, 0}, {192, 64, 64}}, "town/wood");
    MapEdit names(s.map, "names");
    const ObjectId lamp = *names.add_entity("light");
    REQUIRE(names.set_key(lamp, "targetname", "brick_lamp"));
    names.commit();
    const std::string before = write_map(s.map.content());

    ReplaceSpec r{"brick", "stone"};
    CHECK(find_all(s.map, r).surfaces == 6);
    CHECK(find_all(s.map, r).values == 1);
    CHECK(find_all(s.map, r, std::span(&b, 1)).objects.empty());
    MapEdit e(s.map, "replace");
    REQUIRE(replace_all(s.map, e, r));
    e.commit();
    CHECK(s.map.content().shaders.name(s.brush(a).faces[0].shader) == "town/stone_old");
    CHECK(*s.entity(lamp).find("targetname") == "stone_lamp");
    s.map.history().undo();
    CHECK(write_map(s.map.content()) == before);

    MapEdit bad(s.map, "bad");
    CHECK_FALSE(replace_all(s.map, bad, {"brick", "two words"}));
    CHECK_FALSE(replace_all(s.map, bad, {"nothing like it", "x"}));
}

TEST_CASE("Only sides that are covered completely stop being drawn", "[make][hide]") {
    Small s;
    // A wall that two crates cover together, and a window in front of another side.
    const ObjectId wall = s.box({{0, 0, 0}, {128, 16, 128}}, "town/brick");
    const ObjectId left = s.box({{0, 16, 0}, {64, 80, 128}}, "town/wood"), right = s.box({{64, 16, 0}, {128, 80, 128}}, "town/wood");
    const ObjectId glass = s.box({{0, -8, 0}, {128, 0, 128}}, "town/glass");
    const ObjectId half = s.box({{128, 0, 0}, {160, 16, 64}}, "town/wood");
    MapEdit e(s.map, "hide");
    const auto done = hide_covered_sides(s.map, e, {}, [](const std::string& n) { return n.find("glass") == std::string::npos; });
    REQUIRE(done);
    e.commit();
    const auto hidden = [&](ObjectId id) { const Brush& b = s.brush(id); return std::count_if(b.faces.begin(), b.faces.end(), [&](const Face& f) { return s.map.content().shaders.name(f.shader) == "common/caulk"; }); };
    CHECK(hidden(wall) == 1);  // towards the crates. Behind the glass it is seen
    CHECK(hidden(left) == 2);  // towards the wall and towards the other crate
    CHECK(hidden(right) == 2);
    CHECK(hidden(glass) == 1); // the wall behind it is solid
    CHECK(hidden(half) == 1);  // the whole of its end
    CHECK(*done == 7);
}

TEST_CASE("Things of one kind are found, and the kinds cover everything", "[make][alike]") {
    Small s;
    const ObjectId a = s.box({{0, 0, 0}, {64, 64, 64}}, "town/brick"), b = s.box({{128, 0, 0}, {192, 64, 64}}, "town/brick"), c = s.box({{256, 0, 0}, {300, 64, 64}}, "town/wood");
    MapEdit e(s.map, "x");
    const auto door = make_entity(s.map, e, std::span(&c, 1), "func_door");
    REQUIRE(door);
    e.commit();
    CHECK(all_alike(s.map, std::span(&a, 1)) == std::vector<ObjectId>{a, b});
    CHECK(all_alike(s.map, std::span(&*door, 1)) == std::vector<ObjectId>{*door});
    const MapContent& map = s.map.content();
    CHECK(kind_of(map, map.entities[0], map.entities[0].primitives[0].get()) == ThingKind::structural);
    CHECK(kind_of(map, s.entity(*door), s.entity(*door).primitives[0].get()) == ThingKind::parts);
    for (int i = 0; i < thing_kinds; ++i) CHECK(std::string(to_string(static_cast<ThingKind>(i))).size() > 3);
    const auto numbers = map_numbers(map);
    CHECK(numbers[0].count == 3);
    CHECK(std::any_of(numbers.begin(), numbers.end(), [](const MapNumber& n) { return n.limit == 1024 && n.count == 1 && n.name.starts_with("Things"); }));
}

TEST_CASE("Balls and rocks are solids of one piece", "[make][shapes]") {
    for (const ShapeKind kind : {ShapeKind::ball, ShapeKind::rock}) {
        for (int sides = 4; sides <= 32; sides += 4) {
            for (unsigned seed = 1; seed < 12; ++seed) {
                ShapeSpec s;
                s.kind = kind, s.sides = sides, s.seed = seed;
                s.box = {{-64, -96, 0}, {64, 96, 80}};
                const auto made = make_shape(s);
                REQUIRE(made.size() == 1);
                const BrushShape shape = build_shape(made[0]);
                INFO(sides << " " << seed << " " << to_string(shape.problem));
                REQUIRE(shape.usable());
                CHECK(shape.bounds.min.z == Approx(0).margin(0.6));
                CHECK(shape.bounds.size().x <= 129);
                CHECK(shape.bounds.size().x > 70);
                if (kind == ShapeKind::ball) break;
            }
        }
    }
}

TEST_CASE("Behaviours have the keys that the game reads", "[make][behaviour]") {
    const auto catalogue = Catalogue::load(spline::path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
    REQUIRE(catalogue);
    for (const BehaviourInfo& info : behaviours()) {
        INFO(info.id);
        Small s;
        const ObjectId a = s.box({{0, 0, 0}, {96, 8, 128}}, "town/wood");
        const std::string before = write_map(s.map.content());
        MapEdit e(s.map, "behave");
        const auto made = add_behaviour(s.map, e, *catalogue, std::span(&a, 1), {info.id, info.usual, info.usual_speed});
        REQUIRE((made || (UNSCOPED_INFO(made.error().text()), false)));
        e.commit();
        for (const ObjectId id : *made) {
            const Entity& x = s.entity(id);
            const EntityClass* c = catalogue->find(x.classname());
            REQUIRE(c);
            if (const std::string* target = x.find("target")) {
                CHECK(std::any_of(s.map.content().entities.begin(), s.map.content().entities.end(), [&](const Entity& o) { return o.find("targetname") && *o.find("targetname") == *target; }));
            }
        }
        const Entity& first = s.entity(made->front());
        const std::string id = info.id;
        if (id == "lift") {
            CHECK(first.classname() == "func_plat");
            CHECK(bounds_of(*first.primitives[0]).min.z == 128); // drawn at the top
            CHECK(*first.find("height") == "128");
            CHECK_FALSE(first.find("targetname"));
        }
        if (id == "fan") {
            CHECK(*first.find("spawnflags") == "9");
            CHECK(first.primitives.size() == 2);
        }
        if (id == "button_door") CHECK(made->size() == 3);
        if (id == "teleport") CHECK(made->size() == 2);
        s.map.history().undo();
        CHECK(write_map(s.map.content()) == before);
    }
}
