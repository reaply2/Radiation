// Bases, cabinets, small detail, balance and fences.
#include "bots/balance.h"
#include "bots/team_base.h"
#include "map/cabinet.h"
#include "map/fence.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/io.h"
#include "map/small_detail.h"
#include "map/stairs.h"
#include "map/terrain.h"
#include "map/check.h"
#include "map/catalogue.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <numbers>
#include <random>
#include <set>
#include <sstream>

using namespace spline;

namespace {

Catalogue test_catalogue() {
    auto loaded = Catalogue::load(std::filesystem::path(SPLINE_TEST_DATA) / "../../data/catalogue/entities.json");
    REQUIRE(loaded);
    return std::move(*loaded);
}

struct World {
    MapDocument document;
    ObjectId box(Vec3 low, Vec3 high, const char* shader = "test/wall") {
        ObjectId id = 0;
        edit([&](MapEdit& e) -> Status {
            const auto made = e.add_primitive(document.content().entities[0].id, make_box(low, high, e.shader(shader), document.content().brush_format));
            id = made ? *made : 0;
            return made ? Status() : Status(made.error());
        });
        return id;
    }
    void room(Vec3 low, Vec3 high, double wall = 16) {
        const Vec3 w{wall, wall, wall}, a = low - w, b = high + w;
        box(a, {b.x, b.y, low.z}), box({a.x, a.y, high.z}, b);
        box({a.x, a.y, low.z}, {low.x, b.y, high.z}), box({high.x, a.y, low.z}, {b.x, b.y, high.z});
        box({low.x, a.y, low.z}, {high.x, low.y, high.z}), box({low.x, high.y, low.z}, {high.x, b.y, high.z});
    }
    void edit(const std::function<Status(MapEdit&)>& change) {
        MapEdit e(document, "Test");
        const Status s = change(e);
        INFO((s ? "" : s.error().message));
        REQUIRE(s);
        e.commit();
    }
    void point(const char* kind, Vec3 at, const char* flags = "2") {
        edit([&](MapEdit& e) -> Status {
            const auto id = e.add_entity(kind);
            char text[96];
            std::snprintf(text, sizeof text, "%g %g %g", at.x, at.y, at.z);
            if (auto s = e.set_key(*id, "origin", text); !s) return s;
            return e.set_key(*id, "spawnflags", flags);
        });
    }
    const Entity& entity(ObjectId id) const { return document.content().entities[document.locate(id).entity]; }
    NavWorld nav() const { return NavWorld::build(document.content(), surface_by_name); }
};

} // namespace

TEST_CASE("A team base has room for everybody and looks to the way out", "[quick][building]") {
    const Catalogue catalogue = test_catalogue();
    World w;
    w.room({0, 0, 0}, {512, 512, 160});
    // A way out in the east: a room beside it, through a door.
    w.room({528, 0, 0}, {1600, 512, 160});
    const auto walls = w.document.content().entities[0].primitives;
    for (const PrimitivePtr& p : walls) {
        const Aabb b = build_shape(*p->brush()).bounds;
        if (b.min.x > 500 && b.max.x < 540 && b.max.z == 160) w.edit([&](MapEdit& e) { return e.remove_primitives(std::vector<ObjectId>{p->id}); });
    }
    w.box({512, 0, 0}, {528, 224, 160}), w.box({512, 288, 0}, {528, 512, 160}), w.box({512, 224, 112}, {528, 288, 160});
    w.box({200, 200, 0}, {260, 260, 96}); // something in the way
    BaseSpec spec;
    spec.place = {240, 320, 0};
    const auto plan = plan_base(w.nav(), w.document.content(), spec);
    REQUIRE(plan);
    REQUIRE(plan->feet.size() == 16);
    int out_of_door = 0;
    for (std::size_t i = 0; i < 16; ++i) {
        const Vec3 p = plan->feet[i];
        CHECK(p.z == 0);
        CHECK((p.x > 18 && p.x < 494 && p.y > 18 && p.y < 494));
        CHECK_FALSE((p.x > 182 && p.x < 278 && p.y > 182 && p.y < 278));
        for (std::size_t k = 0; k < i; ++k) CHECK(std::hypot(p.x - plan->feet[k].x, p.y - plan->feet[k].y) >= 55);
        const double yaw = plan->yaw[i] * std::numbers::pi / 180;
        out_of_door += dot(normalized(Vec3{520 - p.x, 256 - p.y, 0}), Vec3{std::cos(yaw), std::sin(yaw), 0}) > 0.7;
    }
    CHECK(out_of_door >= 12);
    std::vector<ObjectId> made;
    w.edit([&](MapEdit& e) -> Status {
        auto ids = add_base(w.document, e, catalogue, spec, *plan);
        if (!ids) return ids.error();
        made = *ids;
        return {};
    });
    REQUIRE(made.size() == 17);
    CHECK(*w.entity(made[0]).find("spawnflags") == "2");
    CHECK(*w.entity(made[16]).find("description") == "Allied Base");
    CHECK(*w.entity(made[16]).find("spawnflags") == "2");
    CHECK(has_view(w.document.content()));
    // A second one keeps away from the first, and tells how many found room.
    spec.axis = true, spec.count = 64;
    const auto more = plan_base(w.nav(), w.document.content(), spec);
    REQUIRE(more);
    for (const Vec3& p : more->feet) for (const Vec3& q : plan->feet) CHECK(std::hypot(p.x - q.x, p.y - q.y) >= 55);
    spec.place = {5000, 5000, 0};
    CHECK_FALSE(plan_base(w.nav(), w.document.content(), spec));
    // The same way for all.
    spec.place = {1000, 200, 0}, spec.yaw = 90, spec.count = 8;
    const auto same = plan_base(w.nav(), w.document.content(), spec);
    REQUIRE(same);
    CHECK(same->yaw == std::vector<int>(8, 90));
}

TEST_CASE("A whole base has what was wanted, and can change its team", "[quick][building]") {
    const Catalogue catalogue = test_catalogue();
    for (const bool capture : {false, true}) {
        World w;
        w.room({0, 0, 0}, {2400, 1200, 256});
        w.box({900, 0, 0}, {916, 500, 256}), w.box({900, 700, 0}, {916, 1200, 256}); // a wide opening
        BaseSpec spec;
        spec.axis = true, spec.place = {400, 600, 0}, spec.count = 12;
        spec.cabinets = spec.post = true, spec.nests = 2, spec.capture = capture;
        const auto plan = plan_base(w.nav(), w.document.content(), spec);
        REQUIRE(plan);
        INFO(plan->missing);
        CHECK(plan->missing.empty());
        CHECK(plan->feet.size() == (capture ? 24 : 12));
        REQUIRE((plan->cabinets && plan->post));
        REQUIRE(plan->nests.size() == 2);
        for (const auto& s : plan->nests) for (const Vec3& p : plan->feet) CHECK(std::hypot(s.at.x - p.x, s.at.y - p.y) >= 90);
        CHECK(length(plan->cabinets->at - plan->post->at) > 90);
        Graph graph;
        std::vector<ObjectId> made;
        w.edit([&](MapEdit& e) -> Status {
            auto ids = add_whole_base(w.document, e, catalogue, graph, spec, *plan);
            if (!ids) return ids.error();
            made = *ids;
            return {};
        });
        const auto count = [&](std::string_view kind) {
            const auto& all = w.document.content().entities;
            return std::count_if(all.begin(), all.end(), [&](const Entity& e) { return e.classname() == kind; });
        };
        CHECK(count("team_CTF_redspawn") == 12);
        CHECK(count("team_CTF_bluespawn") == (capture ? 12 : 0));
        CHECK(count("team_WOLF_checkpoint") == (capture ? 1 : 0));
        CHECK(count("misc_mg42") == 2);
        CHECK(count("func_constructible") == (capture ? 2 : 1));
        CHECK(count("trigger_heal") == 1);
        CHECK(has_view(w.document.content()));
        const auto found = find_base(w.document, made[0]);
        REQUIRE(found);
        CHECK(found->capture == capture);
        CHECK(found->points == 12);
        const auto change = [&](const FoundBase& base, bool axis, const std::string& name) {
            MapEdit e(w.document, "Team");
            const Status s = change_base(base, axis, name, w.document, e, catalogue, graph);
            if (s) e.commit();
            return static_cast<bool>(s);
        };
        if (capture) {
            CHECK_FALSE(change(*found, false, ""));
            continue;
        }
        CHECK(found->axis);
        CHECK(found->name == "Axis Base");
        REQUIRE(change(*found, false, found->name));
        CHECK(count("team_CTF_redspawn") == 0);
        CHECK(count("team_CTF_bluespawn") == 12);
        const auto now = find_base(w.document, made[0]);
        REQUIRE(now);
        CHECK_FALSE(now->axis);
        CHECK(now->name == "Allied Base");
        for (const Entity& e : w.document.content().entities) {
            if (e.classname() == "team_WOLF_objective") CHECK(*e.find("spawnflags") == "2");
            if (e.classname() == "func_constructible") CHECK(*e.find("spawnflags") == "8"); // the command post came along
        }
        // An own name stays.
        REQUIRE(change(*now, true, "Old Town"));
        const auto last = find_base(w.document, made[0]);
        REQUIRE(last);
        CHECK(last->name == "Old Town");
        REQUIRE(change(*last, false, last->name));
        CHECK(find_base(w.document, made[0])->name == "Old Town");
        for (const Entity& e : w.document.content().entities) if (e.classname() == "func_constructible") CHECK(*e.find("spawnflags") == "8");
    }
}

TEST_CASE("Cabinets come with the areas that refill players", "[quick][building]") {
    const Catalogue catalogue = test_catalogue();
    World w;
    for (const double yaw : {0.0, 90.0, 235.0}) {
        CabinetSpec spec;
        spec.floor = {100, 200, 0}, spec.yaw = yaw;
        std::vector<ObjectId> ids;
        w.edit([&](MapEdit& e) -> Status {
            auto made = add_cabinets(w.document, e, catalogue, spec);
            if (!made) return made.error();
            ids = *made;
            return {};
        });
        REQUIRE(ids.size() == 6);
        std::set<std::string> names;
        for (const Entity& e : w.document.content().entities) if (const std::string* n = e.find("targetname")) CHECK(names.insert(*n).second);
        int areas = 0;
        for (const ObjectId id : ids) {
            const Entity& e = w.entity(id);
            if (!e.classname().starts_with("trigger_")) continue;
            ++areas;
            REQUIRE(e.find("target"));
            CHECK(names.contains(*e.find("target")));
            REQUIRE(e.primitives.size() == 1);
            CHECK(build_shape(*e.primitives[0]->brush()).usable());
            // Somebody who stands in front of it is inside.
            const double a = yaw * std::numbers::pi / 180;
            Vec3 at = spec.floor + Vec3{std::cos(a) * 38, std::sin(a) * 38, 40};
            if (e.classname() == "trigger_heal") at = at + Vec3{-std::sin(a) * 24, std::cos(a) * 24, 0};
            if (e.classname() == "trigger_ammo") at = at - Vec3{-std::sin(a) * 24, std::cos(a) * 24, 0};
            for (const Face& f : e.primitives[0]->brush()->faces) CHECK(dot(f.plane().normal, at) < f.plane().dist);
        }
        CHECK(areas == 3);
    }
    CabinetSpec none;
    none.health = none.ammo = false;
    MapEdit e(w.document, "Test");
    CHECK_FALSE(add_cabinets(w.document, e, catalogue, none));
}

TEST_CASE("Only small blocks inside of a closed map become detail", "[quick][building]") {
    World w;
    w.room({0, 0, 0}, {1024, 1024, 256});
    w.point("info_player_deathmatch", {500, 500, 40});
    const ObjectId crate = w.box({200, 200, 0}, {264, 264, 64}), pillar = w.box({600, 600, 0}, {632, 632, 256});
    w.box({300, 0, 0}, {316, 700, 256}); // a wall that hides something
    const auto in = [&](ObjectId id) { const auto s = find_small_blocks(w.document.content()); return std::find(s.found.begin(), s.found.end(), id) != s.found.end(); };
    CHECK(in(crate));
    CHECK(in(pillar));
    CHECK(find_small_blocks(w.document.content()).found.size() == 2);
    MapContent copy = w.document.content();
    std::vector<ObjectId> changed;
    CHECK(make_small_detail(copy, nullptr, &changed) == 2);
    CHECK(count_objects(copy).detail_brushes == 2);
    MapContent back = copy;
    undo_small_detail(back, changed);
    CHECK(count_objects(back).detail_brushes == 0);
    CHECK(count_objects(w.document.content()).detail_brushes == 0);
    CHECK(write_map(copy) != write_map(w.document.content()));
    // A small block that closes a hole in the wall stays structural.
    const auto parts = w.document.content().entities[0].primitives;
    for (const PrimitivePtr& p : parts) if (build_shape(*p->brush()).bounds.min.x == 1024) w.edit([&](MapEdit& e) { return e.remove_primitives(std::vector<ObjectId>{p->id}); });
    w.box({1024, -16, 0}, {1040, 400, 256}), w.box({1024, 440, 0}, {1040, 1040, 256}), w.box({1024, 400, 40}, {1040, 440, 256});
    const ObjectId plug = w.box({1024, 400, 0}, {1040, 440, 40});
    CHECK(find_small_blocks(w.document.content()).closed);
    CHECK_FALSE(in(plug));
    CHECK(in(crate));
    // The same with one that reaches far into the room.
    w.edit([&](MapEdit& e) { return e.remove_primitives(std::vector<ObjectId>{plug}); });
    CHECK_FALSE(find_small_blocks(w.document.content()).closed); // a hole now
    CHECK(find_small_blocks(w.document.content()).found.empty());
    const ObjectId beam = w.box({900, 400, 0}, {1040, 440, 40});
    CHECK_FALSE(in(beam));
    CHECK(in(crate));
}

TEST_CASE("The balance check knows who is closer and what can be seen", "[quick][bots][building]") {
    World w;
    w.room({0, 0, 0}, {4096, 512, 256});
    for (int i = 0; i < 4; ++i) w.point("team_CTF_redspawn", {64, 64.0 + i * 64, 24}), w.point("team_CTF_bluespawn", {4000, 64.0 + i * 64, 24});
    // The Allies steal it (team_CTF_redflag), and it lies close to them.
    w.point("team_CTF_redflag", {3400, 256, 24}, "0");
    w.edit([&](MapEdit& e) { return e.set_key(w.document.content().entities.back().id, "targetname", "papers"); });
    JobSystem jobs;
    auto b = check_balance(w.document.content(), surface_by_name, {}, jobs);
    REQUIRE(b);
    REQUIRE(b->rows.size() == 1);
    CHECK(b->rows[0].attackers == 4);
    CHECK(b->rows[0].allies == Catch::Approx(600 / 256.0).margin(0.7));
    CHECK(b->rows[0].axis == Catch::Approx(3336 / 256.0).margin(1.5));
    CHECK(b->rows[0].problem.find("Allies attack") != std::string::npos);
    REQUIRE(b->seen.size() == 2);
    CHECK(b->seen[0].from_spawn);
    CHECK(b->seen[0].seen == 4);
    // Walls in front of both bases, with a way around.
    w.box({1000, 0, 0}, {1016, 400, 256}), w.box({1300, 100, 0}, {1316, 512, 256}), w.box({2900, 0, 0}, {2916, 400, 256}), w.box({3200, 100, 0}, {3216, 512, 256});
    b = check_balance(w.document.content(), surface_by_name, {}, jobs);
    REQUIRE(b);
    for (const SeenSpawns& s : b->seen) CHECK_FALSE(s.from_spawn);
    w.edit([&](MapEdit& e) {
        std::vector<ObjectId> reds;
        for (const Entity& x : w.document.content().entities) if (x.classname() == "team_CTF_redspawn") reds.push_back(x.id);
        return e.remove(reds);
    });
    CHECK_FALSE(check_balance(w.document.content(), surface_by_name, {}, jobs));
}

TEST_CASE("Fences follow the ground, and get more posts when they grow", "[quick][building]") {
    World w;
    w.box({-1000, -1000, -16}, {1000, 1000, 0});
    // A ramp from 0 to 128.
    w.edit([&](MapEdit& e) -> Status {
        const std::vector<Vec3> p{{200, -200, 0}, {200, 200, 0}, {456, -200, 0}, {456, 200, 0}, {456, -200, 128}, {456, 200, 128}};
        const auto id = e.add_primitive(w.document.content().entities[0].id, *make_hull(p, e.shader("test/grass"), w.document.content().brush_format));
        return id ? Status() : Status(id.error());
    });
    for (const bool uneven : {false, true}) for (const FenceKind kind : fence_kinds) {
        Fence f = usual_fence(kind);
        f.random = uneven, f.random_missing = 30;
        f.corners = {{0, 0, 0}, {450, 0, 125}, {450, 150, 125}};
        ObjectId id = 0;
        w.edit([&](MapEdit& e) -> Status {
            const auto made = add_fence(w.document, e, f, "test/wood");
            if (made) id = *made;
            return made ? Status() : Status(made.error());
        });
        const auto found = [&] {
            const auto all = find_fences(w.document, std::span(&id, 1));
            REQUIRE(all.size() == 1);
            return all[0];
        };
        CAPTURE(to_string(kind));
        FoundFence now = found();
        CHECK(now.as_made);
        CHECK(now.fence.corners.size() == 3);
        const auto ground = ground_of(w.document.content(), id);
        for (const Vec3& p : now.line.posts) CHECK(std::abs(*ground(p.x, p.y, p.z) - p.z) < 0.6);
        for (std::size_t i = 1; i < now.line.posts.size(); ++i) CHECK(std::hypot(now.line.posts[i].x - now.line.posts[i - 1].x, now.line.posts[i].y - now.line.posts[i - 1].y) <= f.spacing + 0.5);
        // Turned and moved it is still one, and scaled it gets more posts.
        w.edit([&](MapEdit& e) { return e.transform(std::span(&id, 1), Transform::rotate({0, 0, 1}, 30, {}), true); });
        CHECK(found().as_made);
        w.edit([&](MapEdit& e) { return e.transform(std::span(&id, 1), Transform::rotate({0, 0, 1}, -30, {}), true); });
        const std::size_t before = found().line.posts.size();
        const Aabb box = bounds_of(w.document, std::span(&id, 1));
        w.edit([&](MapEdit& e) { return resize(w.document, e, std::span(&id, 1), 1, true, box.size().y * 2, true); });
        now = found();
        CHECK(now.as_made);
        CHECK(now.line.posts.size() > before);
        CHECK(now.fence.height == f.height);
        w.edit([&](MapEdit& e) { return resize(w.document, e, std::span(&id, 1), 2, true, 16, true); });
        CHECK(found().fence.height == f.height + 16);
        // Without the switch it is stretched.
        now = found();
        now.fence.fit = false;
        w.edit([&](MapEdit& e) { return change_fence(w.document, e, id, now.fence, false); });
        const std::size_t posts = found().line.posts.size();
        w.edit([&](MapEdit& e) { return resize(w.document, e, std::span(&id, 1), 0, true, 512, true); });
        CHECK(found().line.posts.size() == posts);
        w.edit([&](MapEdit& e) { return e.remove(std::span(&id, 1)); });
    }
    // What is written in the key by hand is hostile.
    ObjectId id = 0;
    w.edit([&](MapEdit& e) -> Status {
        const auto made = add_fence(w.document, e, {.corners = {{0, 0, 0}, {300, 0, 0}}}, "test/wood");
        if (made) id = *made;
        return made ? Status() : Status(made.error());
    });
    const std::string good = *w.entity(id).find(fence_key);
    std::mt19937 random(5);
    for (int i = 0; i < 400; ++i) {
        std::string bad = good;
        for (int k = 0; k < 4; ++k) bad[random() % bad.size()] = "0123456789 -.xe"[random() % 15];
        w.edit([&](MapEdit& e) { return e.set_key(id, fence_key, bad); });
        for (const FoundFence& f : find_fences(w.document, std::span(&id, 1))) {
            MapEdit e(w.document, "Test");
            static_cast<void>(change_fence(w.document, e, id, f.fence));
        }
    }
}

TEST_CASE("Fences stand on painted hills, whatever kind is chosen", "[quick][building]") {
    World w;
    w.box({-16, -16, -16}, {0, 0, 0}); // the map needs its first entity
    TerrainSpec spec;
    spec.x0 = spec.y0 = -1024, spec.x1 = spec.y1 = 1024, spec.texture = "test/grass";
    std::vector<ObjectId> made;
    w.edit([&](MapEdit& e) -> Status {
        auto r = add_terrain(w.document, e, spec);
        if (!r) return r.error();
        made = *r;
        return {};
    });
    // Hills, and valleys that come close to the hidden floor 256 below.
    const auto hill = [](double x, double y) { return 170 * std::sin(x / 210) * std::cos(y / 260) - 40; };
    w.edit([&](MapEdit& e) {
        std::vector<ObjectId> patches;
        for (const PrimitivePtr& p : w.entity(made[0]).primitives) if (p->patch()) patches.push_back(p->id);
        return e.change(patches, [&](Primitive& p) -> Status {
            for (PatchPoint& q : std::get<Patch>(p.data).points) q.position.z = hill(q.position.x, q.position.y);
            return {};
        });
    });
    const auto ground = ground_of(w.document.content());
    for (double x = -900; x < 900; x += 37) for (double y = -900; y < 900; y += 131) {
        const auto z = ground(x, y, -256); // the hidden floor is closer, and still not the ground
        REQUIRE(z);
        CHECK(std::abs(*z - hill(x, y)) < 14);
    }
    Fence f = usual_fence(FenceKind::fence);
    f.corners = {{-800, -300, *ground(-800, -300, 0)}, {700, -200, *ground(700, -200, 0)}, {650, 600, *ground(650, 600, 0)}};
    ObjectId id = 0;
    w.edit([&](MapEdit& e) -> Status {
        const auto r = add_fence(w.document, e, f, "test/wood");
        if (r) id = *r;
        return r ? Status() : Status(r.error());
    });
    // The way the Inspector does it, twice around, so that nothing sinks bit by bit.
    for (int round = 0; round < 2; ++round) for (const FenceKind kind : {FenceKind::planks, FenceKind::wall, FenceKind::railing, FenceKind::fence}) {
        CAPTURE(to_string(kind), round);
        FoundFence now = find_fences(w.document, std::span(&id, 1)).at(0);
        const Fence usual = usual_fence(kind);
        now.fence.kind = kind, now.fence.height = usual.height, now.fence.spacing = usual.spacing;
        w.edit([&](MapEdit& e) { return change_fence(w.document, e, id, now.fence); });
        now = find_fences(w.document, std::span(&id, 1)).at(0);
        CHECK(now.as_made);
        CHECK(now.line.posts.size() < 200);
        const auto& at = now.line.posts;
        for (std::size_t i = 0; i < at.size(); ++i) {
            CHECK(std::abs(*ground(at[i].x, at[i].y, at[i].z) - at[i].z) < 0.6);
            for (double t = 0; i + 1 < at.size() && t < 1; t += 0.125) {
                const Vec3 p = at[i] + (at[i + 1] - at[i]) * t;
                CHECK(std::abs(*ground(p.x, p.y, p.z) - p.z) < 13);
            }
        }
    }
}

TEST_CASE("Randomized fences have uneven boards, and stay what they are", "[quick][building]") {
    World w;
    w.box({-2000, -1000, -16}, {2000, 1000, 0});
    for (const FenceKind kind : {FenceKind::fence, FenceKind::planks}) {
        CAPTURE(to_string(kind));
        Fence f = usual_fence(kind);
        f.corners = {{-900, 0, 0}, {900, 0, 0}};
        ObjectId id = 0;
        w.edit([&](MapEdit& e) -> Status {
            const auto made = add_fence(w.document, e, f, "test/wood");
            if (made) id = *made;
            return made ? Status() : Status(made.error());
        });
        const auto boxes = [&] {
            std::vector<Aabb> out;
            for (const PrimitivePtr& p : w.entity(id).primitives) {
                const BrushShape shape = build_shape(*p->brush());
                CHECK(shape.usable());
                out.push_back(shape.bounds);
            }
            return out;
        };
        const auto found = [&] { return find_fences(w.document, std::span(&id, 1)).at(0); };
        const auto change = [&](const Fence& to) { w.edit([&](MapEdit& e) { return change_fence(w.document, e, id, to); }); CHECK(found().as_made); };
        const auto same = [](const std::vector<Aabb>& a, const std::vector<Aabb>& b, std::size_t first, std::size_t count) {
            for (std::size_t i = first; i < first + count; ++i) if (length(a[i].min - b[i].min) + length(a[i].max - b[i].max) > 0.01) return false;
            return true;
        };
        const auto plain = boxes();
        const std::size_t posts = found().line.posts.size();
        // Only what is asked for changes.
        f = found().fence;
        f.random = true, f.random_height = f.random_width = f.random_missing = 0;
        change(f);
        REQUIRE(boxes().size() == plain.size());
        CHECK(same(boxes(), plain, 0, plain.size()));
        f.random_missing = 30;
        change(f);
        const std::size_t boards = plain.size() - posts, left = boxes().size() - posts;
        CHECK(left < boards);
        CHECK(left > boards / 2);
        f.random_missing = 0, f.random_height = 6;
        change(f);
        auto now = boxes();
        REQUIRE(now.size() == plain.size());
        double lowest = 1e9, highest = -1e9;
        for (std::size_t i = posts; i < now.size(); ++i) {
            CHECK(std::abs(now[i].max.z - plain[i].max.z) <= 6.2);
            CHECK(now[i].min.z > 0);
            lowest = std::min(lowest, now[i].max.z - plain[i].max.z), highest = std::max(highest, now[i].max.z - plain[i].max.z);
        }
        CHECK(highest - lowest > 5);
        // Planks of different width still fill the gap between two posts, and never touch.
        f.random_height = 0, f.random_width = 60;
        change(f);
        now = boxes();
        REQUIRE(now.size() == plain.size());
        CHECK_FALSE(same(now, plain, posts, boards));
        if (kind == FenceKind::planks) {
            for (std::size_t i = posts + 1; i < now.size(); ++i) {
                if (now[i].size().x > 60 || now[i - 1].size().x > 60) continue; // the long ones
                CHECK(now[i].size().x > 2);
                CHECK(now[i].min.x - now[i - 1].max.x > 1);
            }
        }
        // Another number is another fence, and the same number the same one.
        f.random_height = 4, f.random_width = 25, f.random_missing = 8;
        change(f);
        const auto first = boxes();
        f.seed = 2;
        change(f);
        const auto second = boxes();
        CHECK((first.size() != second.size() || !same(first, second, 0, first.size())));
        f.seed = 1;
        change(f);
        REQUIRE(boxes().size() == first.size());
        CHECK(same(boxes(), first, 0, first.size()));
        // Mirrored and turned it is still known, and gets longer.
        w.edit([&](MapEdit& e) { return e.transform(std::span(&id, 1), Transform::scale({-1, 1, 1}, {}), true); });
        CHECK(found().as_made);
        w.edit([&](MapEdit& e) { return e.transform(std::span(&id, 1), Transform::rotate({0, 0, 1}, 37, {}), true); });
        CHECK(found().as_made);
        w.edit([&](MapEdit& e) { return resize(w.document, e, std::span(&id, 1), 0, true, 2400, true); });
        CHECK(found().as_made);
        CHECK(found().fence.random);
        w.edit([&](MapEdit& e) { return e.remove(std::span(&id, 1)); });
    }
    // Keys from before have no such words.
    ObjectId id = 0;
    w.edit([&](MapEdit& e) -> Status {
        const auto made = add_fence(w.document, e, {.corners = {{0, 0, 0}, {300, 0, 0}}}, "test/wood");
        if (made) id = *made;
        return made ? Status() : Status(made.error());
    });
    std::string old = *w.entity(id).find(fence_key);
    old.erase(old.find(" random"), old.find(" parts") - old.find(" random"));
    w.edit([&](MapEdit& e) { return e.set_key(id, fence_key, old); });
    const auto again = find_fences(w.document, std::span(&id, 1));
    REQUIRE(again.size() == 1);
    CHECK(again[0].as_made);
    CHECK_FALSE(again[0].fence.random);
}

TEST_CASE("A railing goes along with the steps", "[quick][stairs][building]") {
    for (const bool spiral : {false, true}) {
        World w;
        Stairs s;
        s.spiral = spiral, s.railing = true, s.box = {{0, 0, 0}, {192, spiral ? 192.0 : 96.0, 128}};
        ObjectId id = 0;
        w.edit([&](MapEdit& e) -> Status {
            const auto made = add_stairs(w.document, e, s, "test/wood");
            if (made) id = *made;
            return made ? Status() : Status(made.error());
        });
        const auto found = [&] {
            const auto all = find_stairs(w.document, std::span(&id, 1));
            REQUIRE(all.size() == 1);
            CHECK(all[0].as_made);
            return all[0];
        };
        CAPTURE(spiral);
        CHECK(found().count == 8);
        CHECK(bounds_of(w.document, std::span(&id, 1)).max.z == Catch::Approx(168));
        w.edit([&](MapEdit& e) { return e.transform(std::span(&id, 1), Transform::rotate({0, 0, 1}, 90, {}), true); });
        CHECK(found().count == 8);
        for (int i = 0; i < 3; ++i) {
            w.edit([&](MapEdit& e) { return e.transform(std::span(&id, 1), Transform::scale(i == 1 ? Vec3{1, -1, 1} : Vec3{-1, 1, 1}, {}), true); });
            CHECK(found().count == 8);
        }
        w.edit([&](MapEdit& e) { return resize(w.document, e, std::span(&id, 1), 2, true, 64, true); });
        CHECK(found().count == 12);
        CHECK(found().stairs.box.max.z == 192);
        CHECK(bounds_of(w.document, std::span(&id, 1)).max.z == Catch::Approx(232));
        Stairs off = found().stairs;
        off.railing = false;
        w.edit([&](MapEdit& e) { return change_stairs(w.document, e, id, off); });
        CHECK(found().count == 12);
        CHECK(bounds_of(w.document, std::span(&id, 1)).max.z == 192);
        off.railing = true;
        w.edit([&](MapEdit& e) { return change_stairs(w.document, e, id, off); });
        CHECK(found().count == 12);
        // Stretched without new steps.
        off.fit = false;
        w.edit([&](MapEdit& e) { return change_stairs(w.document, e, id, off, false); });
        w.edit([&](MapEdit& e) { return resize(w.document, e, std::span(&id, 1), 2, true, 100, true); });
        CHECK(found().count == 12);
    }
}

TEST_CASE("Small blocks of a map file", "[.][realdetail]") {
    const char* list = std::getenv("SPLINE_MAPS"); // files with ; between them. They are only read
    if (!list) SKIP("SPLINE_MAPS is not set.");
    std::stringstream in(list);
    for (std::string file; std::getline(in, file, ';');) {
        const auto text = read_file(path_from_utf8(file), 1ull << 28);
        REQUIRE(text);
        const auto map = parse_map(*text);
        REQUIRE(map);
        const auto begin = std::chrono::steady_clock::now();
        const SmallBlocks s = find_small_blocks(map->map);
        std::printf("%s: %zu of %zu, closed %d, %.0f ms\n", file.c_str(), s.found.size(), s.structural, s.closed, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
    }
}
