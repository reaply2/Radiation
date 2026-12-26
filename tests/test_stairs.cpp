// Stairs that make new steps when their size changes, and spirals.
#include "map/building.h"
#include "map/io.h"
#include "map/stairs.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

using namespace spline;

namespace {

struct Built {
    MapDocument document;
    ObjectId id = 0;
    explicit Built(const Stairs& s) {
        REQUIRE(edit([&](MapEdit& e) -> Status {
            const auto made = add_stairs(document, e, s, "test/wood");
            if (made) id = *made;
            return made ? Status() : Status(made.error());
        }));
    }
    template <class F> bool edit(const F& change) {
        MapEdit e(document, "Test");
        if (!change(e)) return false;
        e.commit();
        return true;
    }
    const std::vector<PrimitivePtr>& parts() const { return document.content().entities[document.locate(id).entity].primitives; }
    FoundStairs found() const {
        const auto all = find_stairs(document, std::span(&id, 1));
        REQUIRE(all.size() == 1);
        return all[0];
    }
    bool stretch(Vec3 factor) {
        return edit([&](MapEdit& e) { return scale(document, e, std::span(&id, 1), Transform::scale(factor, bounds_of(document, std::span(&id, 1)).min), true); });
    }
    // The highest ground under this point, not higher than `from`.
    double ground(double x, double y, double from) const {
        double best = -1e9;
        for (const PrimitivePtr& p : parts()) {
            double low = -1e9, high = 1e9;
            bool inside = true;
            for (const Face& f : p->brush()->faces) {
                const Plane plane = f.plane();
                const double rest = plane.dist - plane.normal.x * x - plane.normal.y * y;
                if (plane.normal.z > 1e-6) high = std::min(high, rest / plane.normal.z);
                else if (plane.normal.z < -1e-6) low = std::max(low, rest / plane.normal.z);
                else if (rest < 0) inside = false;
            }
            if (inside && low < high && high <= from) best = std::max(best, high);
        }
        return best;
    }
};

Stairs straight() {
    Stairs s;
    s.box = {{0, 0, 0}, {192, 64, 128}};
    return s;
}
Stairs spiral() {
    Stairs s;
    s.spiral = true;
    s.box = {{-96, -96, 0}, {96, 96, 256}};
    return s;
}

} // namespace

TEST_CASE("Stairs make as many steps as their new height needs", "[stairs][building]") {
    Built b(straight());
    CHECK(b.parts().size() == 8);
    REQUIRE(b.edit([&](MapEdit& e) { return resize(b.document, e, std::span(&b.id, 1), 2, true, 128, true); }));
    CHECK(b.parts().size() == 16);
    const Aabb box = bounds_of(b.document, std::span(&b.id, 1));
    CHECK(box.max.z == 256);
    CHECK(box.max.x == 192);
    CHECK(b.found().as_made);
    CHECK(b.found().stairs.rise() == 16);
    // Lower from above, longer, and to a height that is no multiple.
    REQUIRE(b.stretch({2, 1, 0.4}));
    CHECK(b.parts().size() == 7);
    CHECK(bounds_of(b.document, std::span(&b.id, 1)).max.x == 384);
    REQUIRE(b.document.history().undo());
    REQUIRE(b.document.history().undo());
    CHECK(b.parts().size() == 8);
    // Without the switch they are stretched, and the switch makes new ones.
    REQUIRE(b.edit([&](MapEdit& e) {
        Stairs s = b.found().stairs;
        s.fit = false;
        return change_stairs(b.document, e, b.id, s, false);
    }));
    REQUIRE(b.stretch({1, 1, 2}));
    CHECK(b.parts().size() == 8);
    CHECK(b.found().count == 8);
    REQUIRE(b.edit([&](MapEdit& e) {
        Stairs s = b.found().stairs;
        s.fit = true;
        return change_stairs(b.document, e, b.id, s);
    }));
    CHECK(b.parts().size() == 16);
}

TEST_CASE("Stairs keep their textures and are found again after turning", "[stairs][building]") {
    for (const bool round : {false, true}) {
        Built b(round ? spiral() : straight());
        // Other tops.
        REQUIRE(b.edit([&](MapEdit& e) -> Status {
            for (const PrimitivePtr& p : std::vector<PrimitivePtr>(b.parts())) {
                for (std::size_t f = 0; f < p->brush()->faces.size(); ++f) {
                    if (p->brush()->faces[f].plane().normal.z > 0.9) if (auto s = e.set_face_shader(p->id, f, "test/carpet"); !s) return s;
                }
            }
            return {};
        }));
        for (const Transform& t : {Transform::rotate({0, 0, 1}, 90, {10, 20, 0}), Transform::rotate({0, 0, 1}, 180, {}), Transform::scale({-1, 1, 1}, {64, 0, 0}), Transform::scale({1, -1, 1}, {}), Transform::move({13, 7, 64})}) {
            REQUIRE(b.edit([&](MapEdit& e) { return e.transform(std::span(&b.id, 1), t, true); }));
            INFO(write_map(b.document.content()));
            const Aabb before = bounds_of(b.document, std::span(&b.id, 1));
            REQUIRE(b.found().as_made);
            REQUIRE(b.stretch({1, 1, 1.5}));
            CHECK(b.parts().size() == (round ? (t.origin.z != 0 ? 25u : 25u) : 12u));
            const Aabb after = bounds_of(b.document, std::span(&b.id, 1));
            CHECK(std::abs(after.min.x - before.min.x) < 0.3);
            CHECK(std::abs(after.max.y - before.max.y) < 0.3);
            for (const PrimitivePtr& p : b.parts()) {
                CHECK(build_shape(*p->brush()).problem == BrushProblem::none);
                for (const Face& f : p->brush()->faces) CHECK(b.document.content().shaders.name(f.shader) == (f.plane().normal.z > 0.9 ? "test/carpet" : "test/wood"));
            }
            REQUIRE(b.document.history().undo());
        }
    }
}

TEST_CASE("One can walk up a spiral", "[stairs][building]") {
    for (const double degrees : {90.0, 270.0, 360.0, 720.0, 1000.0}) {
        for (const bool right : {false, true}) {
            for (const Vec3 size : {Vec3{192, 192, 384}, Vec3{320, 200, 500}, Vec3{128, 128, 200}}) {
                Stairs s = spiral();
                s.box = {{0, 0, 0}, size};
                s.degrees = degrees, s.right = right, s.heading = Heading::north, s.pole = !right;
                Built b(s);
                CHECK(b.parts().size() == static_cast<std::size_t>(s.steps() + (s.pole ? 1 : 0)));
                CHECK(s.rise() <= 16);
                CHECK(s.steps() >= degrees / 45);
                double at = 0;
                const double first = std::numbers::pi * 1.5; // from the south
                for (double t = 0.002; t < 1; t += 0.002) {
                    const double angle = first + degrees * std::numbers::pi / 180 * t * (right ? -1 : 1);
                    const double now = b.ground(size.x / 2 + std::cos(angle) * size.x * 0.33, size.y / 2 + std::sin(angle) * size.y * 0.33, at + 18);
                    CHECK(now >= at - 0.01);
                    CHECK(now > 0);
                    at = now;
                }
                CHECK(at == Catch::Approx(size.z));
            }
        }
    }
}

TEST_CASE("A spiral keeps its pole when it grows, and does not creep", "[stairs][building]") {
    Built b(spiral());
    REQUIRE(b.stretch({2, 2, 2}));
    const Stairs s = b.found().stairs;
    CHECK(b.found().count == 32);
    CHECK(s.degrees == 720); // twice as high goes around twice
    CHECK(s.middle == 32);
    CHECK(s.box.size().x == Catch::Approx(384).margin(0.6));
    const Aabb pole = build_shape(*b.parts().back()->brush()).bounds;
    CHECK(pole.size().x < 34);
    // Up and down many times.
    const Aabb before = bounds_of(b.document, std::span(&b.id, 1));
    for (int i = 0; i < 20; ++i) {
        REQUIRE(b.edit([&](MapEdit& e) { return resize(b.document, e, std::span(&b.id, 1), 2, true, i % 2 ? -48 : 48, true); }));
        REQUIRE(b.edit([&](MapEdit& e) { return resize(b.document, e, std::span(&b.id, 1), 0, true, i % 2 ? -48 : 48, true); }));
    }
    const Aabb after = bounds_of(b.document, std::span(&b.id, 1));
    CHECK(std::abs(after.size().x - before.size().x) < 1);
    CHECK(std::abs(after.min.y - before.min.y) < 1);
    CHECK(after.max.z == before.max.z);
}

TEST_CASE("Steps that somebody changed are left alone", "[stairs][building]") {
    Built b(straight());
    REQUIRE(b.edit([&](MapEdit& e) { return e.translate(std::vector<ObjectId>{b.parts()[3]->id}, {0, 40, 0}); }));
    CHECK_FALSE(b.found().as_made);
    REQUIRE(b.stretch({1, 1, 2}));
    CHECK(b.parts().size() == 8);
    REQUIRE(b.edit([&](MapEdit& e) { return change_stairs(b.document, e, b.id, b.found().stairs); }));
    CHECK(b.found().as_made);
    CHECK(b.parts().size() == 16);
    // Older stairs have no key. They are found, and stay as they were until somebody wants it.
    REQUIRE(b.edit([&](MapEdit& e) { return e.remove_key(b.id, stairs_key); }));
    const FoundStairs old = b.found();
    CHECK_FALSE(old.marked);
    CHECK_FALSE(old.stairs.fit);
    CHECK(old.stairs.step == 16);
    REQUIRE(b.stretch({1, 1, 2}));
    CHECK(b.parts().size() == 16);
    // Two boxes beside each other are no stairs.
    MapDocument other;
    MapEdit e(other, "Two");
    const auto group = e.add_entity("func_group");
    REQUIRE(group);
    REQUIRE(e.add_primitive(*group, make_box({0, 0, 0}, {64, 64, 64}, e.shader("a/b"))));
    REQUIRE(e.add_primitive(*group, make_box({100, 0, 0}, {164, 64, 64}, e.shader("a/b"))));
    CHECK(find_stairs(other, std::vector<ObjectId>{*group}).empty());
}

TEST_CASE("A damaged description of stairs does no harm", "[stairs][building]") {
    Built b(spiral());
    std::mt19937 random(5);
    const std::string good = *b.document.content().entities[b.document.locate(b.id).entity].find(stairs_key);
    for (int i = 0; i < 400; ++i) {
        std::string bad = good;
        for (int k = 0; k < 4; ++k) bad[random() % bad.size()] = static_cast<char>(' ' + random() % 90);
        if (i % 5 == 0) bad.resize(random() % bad.size());
        std::replace(bad.begin(), bad.end(), '"', '-'); // the file format has no such letter in a value
        REQUIRE(b.edit([&](MapEdit& e) { return e.set_key(b.id, stairs_key, bad); }));
        const auto found = find_stairs(b.document, std::span(&b.id, 1));
        if (!found.empty()) static_cast<void>(make_stairs(found[0].stairs, 0, FaceFormat::quake));
        REQUIRE(b.stretch({1, 1, i % 2 ? 0.5 : 2}));
    }
}

TEST_CASE("Stairs of any size stay stairs, however often they are scaled", "[stairs][building]") {
    std::mt19937 random(11);
    const auto pick = [&](int low, int high) { return static_cast<double>(low + static_cast<int>(random() % static_cast<unsigned>(high - low + 1))); };
    int lost = 0;
    for (int i = 0; i < 300; ++i) {
        Stairs s = i % 4 ? spiral() : straight();
        const Vec3 at{pick(-200, 200) * 8, pick(-200, 200) * 8, pick(-20, 20) * 8};
        s.box = {at, at + Vec3{pick(6, 60) * 8, pick(6, 60) * 8, pick(2, 60) * 8}};
        s.heading = static_cast<Heading>(random() % 4), s.right = random() % 2, s.pole = random() % 3 != 0;
        s.degrees = pick(3, 40) * 30, s.middle = pick(0, 12) * 8;
        Built b(s);
        for (int k = 0; k < 6; ++k) {
            const FoundStairs f = b.found();
            CAPTURE(i, k, write_map(b.document.content()).substr(0, 400), f.count, f.stairs.steps());
            if (!f.as_made || f.count != f.stairs.steps()) {
                ++lost;
                CHECK(f.as_made);
                CHECK(f.count == f.stairs.steps());
                break;
            }
            const int axis = static_cast<int>(random() % 3);
            const Aabb box = bounds_of(b.document, std::span(&b.id, 1));
            const double by = std::max(pick(-8, 12) * 8, 24 - box.size()[axis]);
            const bool upper = random() % 2;
            const double exact = (random() % 2 ? by : by * 1.03) * (upper ? 1 : -1);
            REQUIRE(b.edit([&](MapEdit& e) { return resize(b.document, e, std::span(&b.id, 1), axis, upper, exact, true); }));
        }
    }
    CHECK(lost == 0);
}

TEST_CASE("A spiral that becomes higher gets more steps and turns on", "[stairs][building]") {
    Stairs s = spiral();
    s.box = {{0, 0, 0}, {128, 128, 128}}; // what a click makes
    Built b(s);
    const auto places = [&] {
        std::vector<Vec3> out;
        for (const PrimitivePtr& p : b.parts()) out.push_back(build_shape(*p->brush()).bounds.center());
        out.pop_back(); // the pole
        return out;
    };
    const std::vector<Vec3> before = places();
    REQUIRE(before.size() == 8);
    double height = 128, turn = 360;
    for (const double by : {8.0, 56.0, 128.0, -64.0, 512.0, 8.0, 100.0}) {
        REQUIRE(b.edit([&](MapEdit& e) { return resize(b.document, e, std::span(&b.id, 1), 2, true, by, true); }));
        height += by;
        const int steps = static_cast<int>(std::ceil(height / 16));
        CHECK(b.found().count == steps);
        turn = b.found().stairs.degrees;
        CHECK(turn == Catch::Approx(steps * 45));
        // Each step is above the one from before that lies in the same direction.
        const std::vector<Vec3> now = places();
        for (std::size_t i = 0; i < now.size(); ++i) {
            CHECK(std::abs(now[i].x - before[i % 8].x) < 0.5);
            CHECK(std::abs(now[i].y - before[i % 8].y) < 0.5);
        }
        CHECK(b.found().stairs.headroom() >= (steps > 8 ? 80 : 0));
    }
    // Wider does not turn it.
    REQUIRE(b.edit([&](MapEdit& e) { return resize(b.document, e, std::span(&b.id, 1), 0, true, 64, true); }));
    CHECK(b.found().stairs.degrees == Catch::Approx(turn));
    // Stretched first, and then made to fit.
    REQUIRE(b.edit([&](MapEdit& e) {
        Stairs off = b.found().stairs;
        off.fit = false;
        return change_stairs(b.document, e, b.id, off, false);
    }));
    const int count = b.found().count;
    REQUIRE(b.stretch({1, 1, 2}));
    CHECK(b.found().count == count);
    REQUIRE(b.edit([&](MapEdit& e) { return change_stairs(b.document, e, b.id, fitted(b.found())); }));
    CHECK(b.found().count == count * 2);
    CHECK(b.found().stairs.degrees == Catch::Approx(turn * 2));
}

TEST_CASE("A low spiral that becomes higher leaves room between its turns", "[stairs][building]") {
    Stairs s = spiral();
    s.box = {{0, 0, 0}, {128, 128, 64}};
    Built b(s);
    CHECK(b.found().count == 8); // only 8 high, because a turn needs that many
    REQUIRE(b.stretch({1, 1, 1.5}));
    CHECK(b.found().count == 8);
    REQUIRE(b.stretch({1, 1, 4}));
    CHECK(b.found().count == 24);
    CHECK(b.found().stairs.degrees == Catch::Approx(1080));
    CHECK(b.found().stairs.headroom() >= player_headroom);
}

TEST_CASE("Stairs in a room that is made higher stay stairs, and the room keeps its walls", "[stairs][building]") {
    Stairs s = spiral();
    s.box = {{32, 32, 0}, {288, 288, 128}};
    s.degrees = 720, s.step = 8;
    Built b(s);
    std::vector<ObjectId> all{b.id};
    REQUIRE(b.edit([&](MapEdit& e) -> Status {
        const ShaderId shader = e.shader("test/wood");
        std::vector<std::variant<Brush, Patch, RawBlock>> data{make_box({0, 0, -8}, {320, 320, 0}, shader, b.document.content().brush_format), make_box({0, 0, 128}, {320, 320, 136}, shader, b.document.content().brush_format)};
        auto made = e.add_primitives(b.document.content().entities[0].id, std::move(data));
        if (!made) return made.error();
        all.insert(all.end(), made->begin(), made->end());
        return {};
    }));
    REQUIRE(b.edit([&](MapEdit& e) { return resize(b.document, e, all, 2, true, 144, true); }));
    CHECK(b.found().as_made);
    CHECK(b.found().count == 32);
    const Aabb roof = bounds_of(b.document, std::span(&all[2], 1));
    CHECK(roof.min.z == 272);
    CHECK(roof.max.z == 280);
}
