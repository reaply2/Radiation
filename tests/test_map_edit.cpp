#include "core/file_io.h"
#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/edit.h"
#include "map/generate.h"
#include "map/io.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <random>

using namespace spline;

namespace {

std::string sink_text() { return *read_file(path_from_utf8(SPLINE_TEST_DATA "/kitchen_sink.map"), 1 << 20); }
MapContent sink() { return std::move(parse_map(sink_text())->map); }

void check_round_trip(const MapContent& map) {
    const auto again = parse_map(write_map(map));
    if (!again) FAIL(again.error().text());
    std::string reason;
    if (!same_meaning(map, again->map, &reason)) FAIL(reason);
    SUCCEED();
}

} // namespace

TEST_CASE("One edit changes one block of the file", "[map][edit]") {
    MapDocument doc(sink());
    const ObjectId brush = doc.content().entities[0].primitives[0]->id;
    MapEdit edit(doc, "Move");
    REQUIRE(edit.translate(std::array{brush}, {8, 0, 0}));
    edit.commit();
    const std::string before = sink_text(), after = write_map(doc.content());
    const std::size_t start = before.find("{\n( 64 64 64 )"), end = before.find("//@$& layer 1");
    CHECK(after.substr(0, start) == before.substr(0, start));
    CHECK(after.substr(after.size() - (before.size() - end)) == before.substr(end));
    CHECK(after.find("// about the lower sides") != std::string::npos);
    CHECK(bounds_of(*doc.content().entities[0].primitives[0]).max.x == Catch::Approx(72));
    check_round_trip(doc.content());
    CHECK(doc.history().modified());
    REQUIRE(doc.history().undo());
    CHECK_FALSE(doc.history().modified());
    CHECK(write_map(doc.content()) == before);
}

TEST_CASE("Undoing everything gives back the original file", "[map][edit]") {
    MapDocument doc(sink());
    const std::string before = sink_text();
    const auto run = [&](const char* label, const auto& body) {
        MapEdit edit(doc, label);
        const Status status = body(edit);
        if (!status) FAIL(status.error().text());
        edit.commit();
        check_round_trip(doc.content());
    };
    const Entity& world = doc.content().entities[0];
    const ObjectId world_id = world.id, brush = world.primitives[0]->id, raw = world.primitives[2]->id;
    const ObjectId tank = doc.content().entities[1].id;
    run("Add", [&](MapEdit& e) -> Status {
        const auto id = e.add_primitive(world_id, make_box({0, 0, 128}, {32, 32, 160}, e.shader("a/b")));
        return id ? Status{} : id.error();
    });
    run("Keys", [&](MapEdit& e) { return e.set_key(world_id, "_color", "0 0 1"); });
    run("Remove key", [&](MapEdit& e) { return e.remove_key(world_id, "mapcoordsmins"); });
    run("Texture", [&](MapEdit& e) { return e.set_shader(std::array{brush}, "x/y"); });
    run("Into the tank", [&](MapEdit& e) { return e.move_to_entity(std::array{brush}, tank); });
    run("Move the tank", [&](MapEdit& e) { return e.translate(std::array{tank}, {1, 1, 1}); });
    CHECK(*doc.content().entities[1].find("origin") == "11 21.5 -29");
    CHECK(bounds_of(*doc.content().entities[1].primitives[0]).min.x == Catch::Approx(1));
    run("Delete", [&](MapEdit& e) { return e.remove_primitives(std::array{raw, raw}); });
    run("New entity", [&](MapEdit& e) -> Status {
        const auto id = e.add_entity("info_null");
        if (!id) return id.error();
        return e.set_key(*id, "origin", "0 0 0");
    });
    run("Delete the tank", [&](MapEdit& e) { return e.remove_entity(tank); });
    const std::string after = write_map(doc.content());
    CHECK(after.find("// the end") != std::string::npos);
    CHECK_FALSE(doc.locate(tank).found());
    int steps = 0;
    while (doc.history().undo()) {
        ++steps;
        check_round_trip(doc.content());
    }
    CHECK(steps == 9);
    CHECK(write_map(doc.content()) == before);
    while (doc.history().redo()) {}
    CHECK(write_map(doc.content()) == after);
}

TEST_CASE("A failed edit leaves no trace", "[map][edit]") {
    MapDocument doc(sink());
    const ObjectId brush = doc.content().entities[0].primitives[0]->id;
    const ObjectId raw = doc.content().entities[0].primitives[2]->id;
    {
        MapEdit edit(doc, "Move all");
        REQUIRE(edit.translate(std::array{brush}, {8, 0, 0}));
        REQUIRE(edit.add_entity("light"));
        const auto status = edit.translate(std::array{brush, raw}, {8, 0, 0});
        CHECK(status.error().code == ErrorCode::unsupported);
    }
    CHECK(write_map(doc.content()) == sink_text());
    CHECK_FALSE(doc.history().can_undo());
}

TEST_CASE("Values that the format cannot store are refused", "[map][edit]") {
    MapDocument doc;
    const ObjectId world = doc.content().entities[0].id;
    MapEdit edit(doc, "Bad");
    CHECK_FALSE(edit.set_key(world, "message", "say \"hi\""));
    CHECK_FALSE(edit.set_key(world, "message", "two\nlines"));
    CHECK_FALSE(edit.set_key(world, "message", std::string(1024, 'x')));
    CHECK(edit.set_key(world, "message", std::string(1023, 'x')));
    CHECK_FALSE(edit.set_key(world, "", "x"));
    CHECK_FALSE(edit.set_key(world, "classname", "light"));
    CHECK_FALSE(edit.remove_key(world, "classname"));
    CHECK_FALSE(edit.remove_key(world, "none"));
    CHECK_FALSE(edit.remove_entity(world));
    CHECK_FALSE(edit.add_entity("worldspawn"));
    CHECK_FALSE(edit.set_key(999, "a", "b"));
    CHECK_FALSE(edit.set_shader(std::array{world}, ""));
    CHECK_FALSE(edit.translate(std::array{world}, {NAN, 0, 0}));
    CHECK_FALSE(edit.add_primitive(world, make_box({0, 0, 0}, {8, 8, 8}, 0, FaceFormat::valve220)));
    edit.commit();
    check_round_trip(doc.content());
}

TEST_CASE("Long random edit sessions undo and redo exactly", "[map][edit]") {
    for (unsigned seed = 1; seed <= 5; ++seed) {
        MapDocument doc(seed % 2 ? sink() : std::move(parse_map(write_map(generate_test_map({120, 8, 30, seed})))->map));
        std::mt19937 random(seed);
        const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(random()) % n; };
        std::vector<std::string> states{write_map(doc.content())};
        for (int step = 0; step < 60; ++step) {
            const auto& entities = doc.content().entities;
            const Entity& entity = entities[pick(entities.size())];
            const ObjectId entity_id = entity.id;
            std::vector<ObjectId> some;
            for (const auto& p : entity.primitives) {
                if (pick(3) == 0) some.push_back(p->id);
            }
            MapEdit edit(doc, "step");
            Status status;
            switch (pick(8)) {
            case 0: status = edit.translate(some, {double(pick(64)), 0.125 * double(pick(8)), -16}); break;
            case 1: status = edit.remove_primitives(some); break;
            case 2: status = edit.move_to_entity(some, entities[pick(entities.size())].id); break;
            case 3: status = edit.set_key(entity_id, "k" + std::to_string(pick(4)), std::to_string(step)); break;
            case 4: status = edit.set_shader(some, "t/" + std::to_string(pick(5))); break;
            case 5: static_cast<void>(edit.add_primitive(entity_id, make_box({0, 0, 0}, {8, 8, double(8 + step)}, edit.shader("n")), 0)); break;
            case 6: static_cast<void>(edit.add_entity("light")); break;
            case 7: status = edit.remove_entity(entity_id); break;
            }
            if (!status || !edit.changed()) continue;
            edit.commit();
            check_round_trip(doc.content());
            states.push_back(write_map(doc.content()));
        }
        REQUIRE(states.size() > 20);
        for (std::size_t i = states.size() - 1; i-- > 0;) {
            REQUIRE(doc.history().undo());
            REQUIRE(write_map(doc.content()) == states[i]);
        }
        for (std::size_t i = 1; i < states.size(); ++i) {
            REQUIRE(doc.history().redo());
            REQUIRE(write_map(doc.content()) == states[i]);
        }
    }
}
