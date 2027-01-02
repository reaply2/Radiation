// One half of a map becomes both.
#include "core/file_io.h"
#include "core/platform.h"
#include "map/building.h"
#include "map/cabinet.h"
#include "map/io.h"
#include "map/mesh.h"
#include "map/terrain.h"
#include "bots/team_base.h"
#include "script/post.h"
#include "script/symmetry.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <random>
#include <set>

using namespace spline;
using Catch::Approx;

namespace {

const Catalogue& entities() {
    static const Catalogue all = *Catalogue::load(path_from_utf8(SPLINE_DATA) / "catalogue" / "entities.json");
    return all;
}
struct Half {
    MapDocument map;
    Graph graph;
    template <class F> void edit(const F& change) {
        MapEdit e(map, "Build");
        const Status s = change(e);
        INFO((s ? std::string() : s.error().text()));
        REQUIRE(s);
        e.commit();
    }
    void box(Vec3 a, Vec3 b, const char* texture = "test/brick") {
        edit([&](MapEdit& e) -> Status { return e.add_primitive(map.content().entities[0].id, make_box(a, b, e.shader(texture), map.content().brush_format)) ? Status() : Error{ErrorCode::internal, "no", "", ""}; });
    }
    ObjectId thing(const char* name, Vec3 at, std::vector<std::pair<std::string, std::string>> keys = {}) {
        ObjectId id = 0;
        edit([&](MapEdit& e) -> Status {
            id = *e.add_entity(name);
            if (auto s = e.set_key(id, "origin", format_vector(at)); !s) return s;
            for (const auto& [k, v] : keys) if (auto s = e.set_key(id, k, v); !s) return s;
            return {};
        });
        return id;
    }
    SymmetryResult make(const SymmetrySpec& spec, const ModelOf& model = {}) {
        MapEdit e(map, "Mirror");
        auto made = make_symmetrical(spec, map, e, entities(), graph, model);
        INFO((made ? std::string() : made.error().text()));
        REQUIRE(made);
        e.commit();
        return *made;
    }
    std::vector<const Entity*> all(std::string_view name) const {
        std::vector<const Entity*> out;
        for (const Entity& e : map.content().entities) if (iequals(e.classname(), name)) out.push_back(&e);
        return out;
    }
};
std::string key(const Entity* e, const char* name) { const std::string* v = e->find(name); return v ? *v : "-"; }

bool solid(const MapContent& map, Vec3 p) {
    for (const Entity& e : map.entities) for (const PrimitivePtr& part : e.primitives) {
        if (const Brush* b = part->brush(); b && std::all_of(b->faces.begin(), b->faces.end(), [&](const Face& f) { return f.plane().distance_to(p) < 0; })) return true;
    }
    return false;
}
double total(const MapContent& map) {
    double sum = 0;
    for (const Entity& e : map.entities) for (const PrimitivePtr& p : e.primitives) if (p->brush()) sum += volume(build_shape(*p->brush()));
    return sum;
}

} // namespace

TEST_CASE("Each half becomes both, mirrored and turned, in one step", "[symmetry]") {
    for (const FaceFormat format : {FaceFormat::quake, FaceFormat::valve220, FaceFormat::brush_primitives}) for (const int axis : {0, 1}) for (const bool high : {false, true}) for (const bool turned : {false, true}) {
        INFO("axis " << axis << " high " << high << " turned " << turned);
        Half h;
        h.edit([&](MapEdit& e) { return e.set_brush_format(format); });
        std::mt19937 random(static_cast<unsigned>(axis * 4 + high * 2 + turned + 1));
        const auto pick = [&](int low, int high_) { return static_cast<double>(low + static_cast<int>(random() % static_cast<unsigned>(high_ - low))); };
        for (int i = 0; i < 60; ++i) {
            const Vec3 a{pick(-900, 800), pick(-900, 800), pick(0, 300)};
            h.edit([&](MapEdit& e) -> Status {
                std::vector<Vec3> corners; // slopes too
                for (int c = 0; c < 8; ++c) corners.push_back(a + Vec3{pick(1, 120), pick(1, 120), pick(1, 90)});
                auto hull = make_hull(corners, e.shader("test/brick"), format);
                if (hull) if (auto made = e.add_primitive(h.map.content().entities[0].id, std::move(*hull)); !made) return made.error();
                return {};
            });
        }
        h.box({-1000, -1000, -16}, {1000, 1000, 0});
        const MapContent before = h.map.content();
        const std::string text = write_map(before);
        SymmetrySpec spec;
        spec.axis = axis, spec.keep_high = high, spec.turned = turned, spec.middle = {24, -40, 0};
        const auto made = h.make(spec);
        CHECK(made.cut >= 1);
        CHECK(made.left.empty());
        const auto again = parse_map(write_map(h.map.content()));
        REQUIRE(again);
        CHECK(again->diagnostics.empty());
        const Transform change = spec.change();
        int wrong = 0, inside = 0;
        for (int i = 0; i < 3000; ++i) {
            const Vec3 p{pick(-900, 900) + 0.37, pick(-900, 900) + 0.41, pick(-20, 400) + 0.43};
            const Vec3 q = spec.side(p) > 0 ? p : change.apply(p);
            if (std::abs(spec.side(p)) < 1) continue;
            const bool was = solid(before, q);
            inside += was;
            wrong += was != solid(again->map, p) || was != solid(again->map, change.apply(p));
        }
        CHECK(inside > 100);
        CHECK(wrong <= 3); // points that lie on a side, after the corners were put on the grid of the file
        // Once more changes nothing.
        const double size = total(h.map.content());
        const std::size_t count = h.map.content().entities[0].primitives.size();
        const MapContent once = h.map.content();
        h.make(spec);
        CHECK(h.map.content().entities[0].primitives.size() == count);
        CHECK(total(h.map.content()) == Approx(size).epsilon(1e-4));
        h.map.history().undo();
        CHECK(write_map(h.map.content()) == write_map(once));
        h.map.history().undo();
        CHECK(write_map(h.map.content()) == text);
    }
}

TEST_CASE("Textures on the other half are the mirror image", "[symmetry]") {
    Half h;
    h.box({100, 0, 0}, {300, 50, 70});
    SymmetrySpec spec;
    spec.keep_high = true;
    h.make(spec);
    const auto& parts = h.map.content().entities[0].primitives;
    REQUIRE(parts.size() == 2);
    const Brush &a = *parts[0]->brush(), &b = *parts[1]->brush();
    REQUIRE(a.faces.size() == b.faces.size());
    for (std::size_t f = 0; f < a.faces.size(); ++f) {
        const auto p = texture_projection(a.faces[f], a.format), q = texture_projection(b.faces[f], b.format);
        for (const Vec3 at : a.faces[f].points) {
            const Vec3 there = spec.change().apply(at);
            const double s = dot(p.s, at) + p.s0 - dot(q.s, there) - q.s0, t = dot(p.t, at) + p.t0 - dot(q.t, there) - q.t0;
            CHECK(std::abs(s) < 0.01);
            CHECK(std::abs(t) < 0.01);
        }
    }
}

TEST_CASE("Spawn points, areas and doors belong to the other team and look the other way", "[symmetry]") {
    for (const bool turned : {false, true}) for (const int axis : {0, 1}) {
        INFO("turned " << turned << " axis " << axis);
        Half h;
        const double x = axis == 0 ? -500 : 100, y = axis == 0 ? 100 : -500;
        h.box({x - 64, y - 64, -16}, {x + 64, y + 64, 0});
        h.thing("team_CTF_redspawn", {x, y, 32}, {{"angle", "30"}, {"target", "gate"}, {"spawnflags", "2"}});
        h.thing("team_CTF_redspawn", {x, y + 20, 32}); // looks along X without saying so
        h.thing("info_notnull", {x + 5, y, 0}, {{"targetname", "gate"}});
        h.thing("team_WOLF_objective", {x, y, 40}, {{"description", "Axis Base"}, {"spawnflags", "1"}});
        h.thing("team_WOLF_checkpoint", {0, 0, 0}, {{"scriptname", "flag"}});
        h.thing("script_multiplayer", {x, y, 0}, {{"scriptname", "game_manager"}});
        h.thing("misc_mg42", {x, y, 24}, {{"angles", "10 30 0"}});
        h.thing("func_door", {x, y, 24}, {{"angle", "-1"}, {"allowteams", "axis,cvops"}});
        h.edit([&](MapEdit& e) -> Status {
            const ObjectId id = *e.add_entity("trigger_multiple");
            if (auto s = e.set_key(id, "spawnflags", "9"); !s) return s; // AXIS_ONLY, BOTONLY
            return e.add_primitive(id, make_box({x, y, 0}, {x + 32, y + 32, 64}, e.shader("common/trigger"))) ? Status() : Error{ErrorCode::internal, "no", "", ""};
        });
        SymmetrySpec spec;
        spec.axis = axis, spec.turned = turned;
        const auto made = h.make(spec);
        CHECK(made.removed == 0);
        CHECK(h.all("team_CTF_redspawn").size() == 2);
        const auto blue = h.all("team_CTF_bluespawn");
        REQUIRE(blue.size() == 2);
        const double yaw = turned ? 210 : axis == 0 ? 150 : 330;
        CHECK(std::atof(key(blue[0], "angle").c_str()) == Approx(yaw));
        CHECK(key(blue[0], "spawnflags") == "2");
        CHECK(key(blue[0], "target") == "gate_2");
        CHECK(key(blue[0], "origin") == format_vector(spec.change().apply({x, y, 32}) + Vec3{}));
        CHECK(key(blue[1], "angle") == (turned || axis == 0 ? "180" : "-"));
        REQUIRE(h.all("info_notnull").size() == 2);
        CHECK(key(h.all("info_notnull")[1], "targetname") == "gate_2");
        const auto areas = h.all("team_WOLF_objective");
        REQUIRE(areas.size() == 2);
        CHECK(key(areas[1], "description") == "Allied Base");
        CHECK(key(areas[1], "spawnflags") == "2");
        CHECK(h.all("team_WOLF_checkpoint").size() == 1); // in the middle
        CHECK(h.all("script_multiplayer").size() == 1);   // the game stops with two
        REQUIRE(h.all("misc_mg42").size() == 2);
        CHECK(key(h.all("misc_mg42")[1], "angles") == format_vector({10, yaw, 0}));
        REQUIRE(h.all("func_door").size() == 2);
        CHECK(key(h.all("func_door")[1], "angle") == "-1");
        CHECK(key(h.all("func_door")[1], "allowteams") == "allies,cvops");
        REQUIRE(h.all("trigger_multiple").size() == 2);
        CHECK(key(h.all("trigger_multiple")[1], "spawnflags") == "10");
        // The same teams when that is wished, and then the name of the area gets a number.
        h.map.history().undo();
        spec.swap_teams = false;
        h.make(spec);
        CHECK(h.all("team_CTF_redspawn").size() == 4);
        CHECK(key(h.all("team_WOLF_objective")[1], "description") == "Axis Base 2");
    }
}

TEST_CASE("Models turn by the side that is symmetrical", "[symmetry]") {
    Half h;
    h.box({-600, 0, 0}, {-500, 10, 10});
    h.thing("misc_model", {-300, 0, 0}, {{"model", "a.md3"}, {"angle", "20"}});
    // Looks along its Y: the same on its left and right of that.
    Model side;
    side.surfaces.emplace_back();
    for (const auto& p : {std::array{20.f, 0.f, 0.f}, std::array{-20.f, 0.f, 0.f}, std::array{10.f, -30.f, 5.f}, std::array{-10.f, -30.f, 5.f}}) side.surfaces[0].vertices.push_back({p, {}, {}});
    Model front = side;
    for (auto& v : front.surfaces[0].vertices) std::swap(v.position[0], v.position[1]);
    for (const Model* m : {&side, &front}) {
        h.make({}, [&](ObjectId) { return m; });
        // The front of it must be the mirror image.
        const double turn = std::atof(key(h.all("misc_model")[1], "angle").c_str()) * std::acos(-1) / 180;
        const double was = 20 * std::acos(-1) / 180;
        const Vec3 local = m == &side ? Vec3{0, -1, 0} : Vec3{-1, 0, 0};
        const auto look = [&](double a) { return Vec3{local.x * std::cos(a) - local.y * std::sin(a), local.x * std::sin(a) + local.y * std::cos(a), 0}; };
        CHECK(look(turn).x == Approx(-look(was).x).margin(1e-6));
        CHECK(look(turn).y == Approx(look(was).y).margin(1e-6));
        h.map.history().undo();
    }
}

TEST_CASE("Painted ground is cut at the middle and mirrored with its paint", "[symmetry]") {
    for (const bool turned : {false, true}) for (const int axis : {0, 1}) for (const double middle : {0.0, 40.0, 64.0, 200.0}) {
        INFO("turned " << turned << " axis " << axis << " middle " << middle);
        Half h;
        h.edit([&](MapEdit& e) -> Status {
            TerrainSpec land;
            land.x0 = land.y0 = -1024, land.x1 = land.y1 = 1024, land.z = 40, land.texture = "test/red";
            const auto made = add_terrain(h.map, e, land);
            if (!made) return made.error();
            std::map<ObjectId, Patch> patches;
            for (const Entity& x : h.map.content().entities) for (const PrimitivePtr& p : x.primitives) if (p->patch()) patches[p->id] = *p->patch();
            sculpt(patches, {SculptMode::raise, {-300, -350, 40}, 500, 90});
            for (auto& [id, patch] : patches) {
                paint_blend(patch, Vec3{-420, -380, 0}, 300, "test/mud");
                if (auto put = e.replace(id, {patch}); !put) return put.error();
            }
            return {};
        });
        const auto look = [](const MapContent& map) {
            std::map<std::pair<long, long>, std::pair<double, int>> out; // ends of the curves: height and paint
            for (const Entity& x : map.entities) for (const PrimitivePtr& p : x.primitives) {
                const Patch* q = p->patch();
                if (!q) continue;
                const auto blend = blend_of(*q);
                for (int a = 0; a < q->width; a += 2) for (int b = 0; b < q->height; b += 2) {
                    const auto i = static_cast<std::size_t>(a * q->height + b);
                    out[{std::lround(q->points[i].position.x * 8), std::lround(q->points[i].position.y * 8)}] = {q->points[i].position.z, blend ? blend->on[i] : 0};
                }
            }
            return out;
        };
        const auto before = look(h.map.content());
        SymmetrySpec spec;
        spec.axis = axis, spec.turned = turned, spec.middle[axis] = middle;
        const auto made = h.make(spec);
        CHECK(made.left.empty());
        if (!turned) CHECK(made.step < 0.01);
        const auto now = look(h.map.content());
        CHECK(now.size() > 200);
        std::size_t painted = 0;
        for (const auto& [at, point] : now) {
            const Vec3 p{static_cast<double>(at.first) / 8, static_cast<double>(at.second) / 8, 0}, q = spec.change().apply(p);
            const double side = spec.side(p);
            if (std::abs(side) < 0.5) continue;
            const auto other = now.find({std::lround(q.x * 8), std::lround(q.y * 8)});
            REQUIRE(other != now.end());
            CHECK(other->second.first == Approx(point.first).margin(0.01));
            CHECK(other->second.second == point.second);
            painted += point.second != 0;
            if (const auto was = before.find(at); side > 1 && was != before.end()) CHECK(was->second == point);
        }
        CHECK(painted > 20);
        h.map.history().undo();
        CHECK(look(h.map.content()) == before);
    }
}

TEST_CASE("Command posts, nests and cabinets work on the other side, with a script of their own", "[symmetry][posts]") {
    Half h;
    h.box({-1000, -500, -16}, {0, 500, 0});
    h.edit([&](MapEdit& e) -> Status {
        for (const PostKind kind : {PostKind::command_post, PostKind::nest}) {
            PostSpec p;
            p.kind = kind, p.who = Builders::axis, p.ready = false, p.place = {-500, kind == PostKind::nest ? 300.0 : -200.0, 0}, p.yaw = 30;
            if (const auto made = add_post(p, h.map, e, entities(), h.graph); !made) return made.error();
        }
        CabinetSpec c;
        c.floor = {-800, 0, 0}, c.yaw = 90;
        if (const auto made = add_cabinets(h.map, e, entities(), c); !made) return made.error();
        return {};
    });
    const std::size_t nodes = h.graph.nodes.size();
    const auto made = h.make({});
    CHECK(made.posts == 2);
    CHECK(made.script_changed);
    CHECK(h.graph.nodes.size() > nodes);
    std::set<std::string> names, groups;
    int allies = 0;
    for (const Entity& e : h.map.content().entities) {
        const std::string* group = e.find("_group");
        if (!group || !e.find("_post") || !groups.insert(*group).second) continue;
        const auto post = find_post(h.map, h.graph, e.id);
        REQUIRE(post);
        CHECK(post->script);
        CHECK_FALSE(post->base.empty());
        CHECK(names.insert(post->base).second);
        if (post->spec.place.x > 0) {
            ++allies;
            CHECK(post->spec.who == Builders::allies);
            CHECK(post->spec.yaw == Approx(150));
            CHECK(post->spec.place.x == Approx(500));
        }
    }
    CHECK(groups.size() == 4);
    CHECK(allies == 2);
    CHECK(h.all("trigger_heal").size() == 2);
    // The area of a cabinet targets its own one. The game stops when there is none.
    std::set<std::string> targets;
    for (const Entity* e : h.all("trigger_heal")) targets.insert(key(e, "target"));
    CHECK(targets.size() == 2);
    // Again: no second script stays behind.
    const std::size_t both = h.graph.nodes.size(), count = h.map.content().entities.size();
    h.make({});
    CHECK(h.graph.nodes.size() == both);
    CHECK(h.map.content().entities.size() == count);
}

TEST_CASE("A camera that would be outside of the map moves inside", "[symmetry]") {
    Half h;
    // A closed room, larger on the right.
    const Aabb in{{-256, -256, 0}, {768, 256, 128}};
    for (int axis = 0; axis < 3; ++axis) for (const bool high : {false, true}) {
        Aabb wall{in.min - Vec3{16, 16, 16}, in.max + Vec3{16, 16, 16}};
        (high ? wall.min : wall.max)[axis] = high ? in.max[axis] : in.min[axis];
        h.box(wall.min, wall.max);
    }
    h.thing("light", {-100, 0, 64});
    const ObjectId camera = h.thing("info_player_intermission", {600, 0, 64}), fine = h.thing("script_multiplayer", {100, 0, 64});
    const auto made = h.make({});
    CHECK(made.moved == std::vector<ObjectId>{camera});
    CHECK(key(&h.map.content().entities[h.map.locate(camera).entity], "origin") == "-100 0 64");
    CHECK(key(&h.map.content().entities[h.map.locate(fine).entity], "origin") == "100 0 64");
}

TEST_CASE("The line is guessed, and impossible wishes are refused", "[symmetry]") {
    Half h;
    h.box({200, -500, 0}, {900, 300, 10});
    h.box({300, -500, 0}, {900, 300, 20});
    const SymmetrySpec guess = guess_symmetry(h.map.content());
    CHECK(guess.axis == 0);
    CHECK(guess.keep_high);
    CHECK(guess.middle.x == 200);
    const std::string text = write_map(h.map.content());
    SymmetrySpec spec;
    for (const double middle : {2000.0, std::nan("")}) {
        spec.keep_high = true, spec.middle.x = middle;
        MapEdit e(h.map, "Nothing");
        CHECK_FALSE(make_symmetrical(spec, h.map, e, entities(), h.graph));
    }
    CHECK(write_map(h.map.content()) == text);
    CHECK_FALSE(static_cast<bool>(make_symmetrical(spec, h.map, *std::make_unique<MapEdit>(h.map, "x"), entities(), h.graph)));
}

// SPLINE_REAL_MAP=<map file> spline_tests "[realsymmetry]". Only reads that file.
TEST_CASE("A real map becomes symmetrical", "[.][realsymmetry]") {
    const char *file = std::getenv("SPLINE_REAL_MAP"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!file) SKIP("Set SPLINE_REAL_MAP.");
    const auto text = read_file(path_from_utf8(file), 256u << 20);
    REQUIRE(text);
    auto map = parse_map(*text);
    REQUIRE(map);
    for (const bool turned : {false, true}) for (const bool high : {false, true}) {
        Graph graph;
        MapDocument document(map->map);
        SymmetrySpec spec = guess_symmetry(document.content());
        spec.turned = turned, spec.keep_high = high;
        const std::string before = write_map(document.content());
        const auto begin = std::chrono::steady_clock::now();
        MapEdit e(document, "Mirror");
        const auto made = make_symmetrical(spec, document, e, entities(), graph);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        if (!made) FAIL(made.error().text());
        e.commit();
        WARN("axis " << spec.axis << " middle " << spec.middle[spec.axis] << " high " << high << " turned " << turned << ": " << made->objects.size() << " new, " << made->removed << " gone, " << made->cut << " cut, " << made->left.size() << " left, step " << made->step << ", " << seconds << " s");
        const std::string after = write_map(document.content());
        const auto again = parse_map(after);
        REQUIRE(again);
        CHECK(write_map(again->map) == after);
        std::size_t bad = 0;
        for (const Entity& x : again->map.entities) for (const PrimitivePtr& p : x.primitives) if (const Brush* b = p->brush()) bad += !build_shape(*b).usable();
        std::size_t was = 0;
        for (const Entity& x : map->map.entities) for (const PrimitivePtr& p : x.primitives) if (const Brush* b = p->brush()) was += !build_shape(*b).usable();
        WARN(bad << " blocks without volume, " << was << " before");
        if (folder && !turned && !high) CHECK(save_file(path_from_utf8(folder) / "mirrored.map", after));
        document.history().undo();
        CHECK(write_map(document.content()) == before);
    }
}
