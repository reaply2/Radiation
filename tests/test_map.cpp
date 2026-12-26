#include "core/platform.h"
#include "map/brush_geometry.h"
#include "map/check.h"
#include "map/edit.h"
#include "map/generate.h"
#include "map/io.h"
#include "temp_dir.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstring>

using namespace spline;
namespace fs = std::filesystem;

namespace {

std::string test_file(const char* name) {
    auto text = read_file(path_from_utf8(std::string(SPLINE_TEST_DATA "/") + name), 1 << 20);
    REQUIRE(text);
    return *text;
}

MapContent parse(std::string text) {
    auto parsed = parse_map(std::move(text));
    if (!parsed) FAIL(parsed.error().text());
    return std::move(parsed->map);
}

std::string with_crlf(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c == '\n') out.push_back('\r');
        out.push_back(c);
    }
    return out;
}

// Forgets the original text of every block, as if all of them were edited.
MapContent forget_text(MapContent map) {
    for (Entity& entity : map.entities) {
        for (KeyValue& kv : entity.keys) kv.raw = {};
        for (PrimitivePtr& p : entity.primitives) {
            if (std::holds_alternative<RawBlock>(p->data)) continue;
            auto copy = std::make_shared<Primitive>(*p);
            copy->raw = {};
            p = std::move(copy);
        }
    }
    return map;
}

void check_same(const MapContent& a, const MapContent& b) {
    std::string reason;
    if (!same_meaning(a, b, &reason)) FAIL(reason);
    SUCCEED();
}

} // namespace

TEST_CASE("An unedited map is written back byte for byte", "[map]") {
    const std::string text = test_file("kitchen_sink.map");
    CHECK(write_map(parse(text)) == text);
    CHECK(write_map(parse(with_crlf(text))) == with_crlf(text));
    CHECK(write_map(parse(text.substr(0, text.size() - 1))) == text.substr(0, text.size() - 1)); // no line break at the end
    CHECK(parse_map("\xEF\xBB\xBF" + text).error().code == ErrorCode::unsupported); // q3map2 cannot read it either
    const std::string tight = "{\n\"classname\"\"worldspawn\"\"a\" \"b\"\n}\n";
    CHECK(write_map(parse(tight)) == tight);
}

TEST_CASE("Every part of a map is understood", "[map]") {
    auto parsed = parse_map(test_file("kitchen_sink.map"));
    REQUIRE(parsed);
    const MapContent& map = parsed->map;
    const MapStats stats = count_objects(map);
    CHECK(stats.entities == 3);
    CHECK(stats.brushes == 1);
    CHECK(stats.detail_brushes + stats.patches + stats.raw_blocks >= 2);
    CHECK(stats.faces == 6);
    REQUIRE(map.layers.size() == 1);
    CHECK(map.layers[0].name == "Roof");
    const Entity& world = map.entities[0];
    CHECK(*world.find("_color") == "1 0.95 0.9");
    CHECK(world.find("empty")->empty());
    const Brush& brush = *world.primitives[0]->brush();
    CHECK(brush.faces[2].tex[1] == -3);
    CHECK(brush.faces[2].flags[0] == contents_detail);
    CHECK(map.shaders.name(brush.faces[2].shader) == "spline_test/wall");
    const Patch& patch = *world.primitives[1]->patch();
    CHECK(patch.at(0, 1).position == Vec3{0, 32, 8.125});
    CHECK(patch.at(2, 0).s == 1);
    CHECK(*map.entities[1].find("unknown_key") == "keep; me # please // ok");
    CHECK(std::any_of(parsed->diagnostics.begin(), parsed->diagnostics.end(), [](const Diagnostic& d) { return d.line > 0; }));
}

TEST_CASE("Rewriting every block keeps the meaning", "[map]") {
    for (const bool crlf : {false, true}) {
        const std::string text = test_file("kitchen_sink.map");
        const MapContent map = parse(crlf ? with_crlf(text) : text);
        const std::string rewritten = write_map(forget_text(map));
        check_same(map, parse(rewritten));
        CHECK(rewritten.find("// about the lower sides") != std::string::npos);
        CHECK(rewritten.find("// a note about the next key") != std::string::npos);
        CHECK(rewritten.find("terrainDef") != std::string::npos);
        if (crlf) CHECK(std::count(rewritten.begin(), rewritten.end(), '\n') == std::count(rewritten.begin(), rewritten.end(), '\r'));
        CHECK(write_map(forget_text(parse(rewritten))) == rewritten); // stable after the first time
    }
}

TEST_CASE("Other brush formats round trip", "[map]") {
    const FaceFormat format = GENERATE(FaceFormat::quake, FaceFormat::brush_primitives, FaceFormat::valve220);
    MapContent map = generate_test_map({200, 10, 20, 5});
    map.brush_format = format;
    const ShaderId odd = map.shaders.intern("strange name;x");
    for (Entity& entity : map.entities) {
        for (PrimitivePtr& p : entity.primitives) {
            if (!p->brush()) continue;
            auto copy = std::make_shared<Primitive>(*p);
            const Aabb box = bounds_of(*p);
            copy->data = make_box(box.min, box.max + Vec3{0.1, 1.0 / 3, 1e-7}, odd, format);
            p = std::move(copy);
        }
    }
    const std::string text = write_map(map);
    const MapContent again = parse(text);
    check_same(map, again);
    CHECK(again.brush_format == format);
    CHECK(write_map(again) == text);
}

TEST_CASE("Numbers survive exactly and never use an exponent", "[map]") {
    MapContent map = generate_test_map({1, 0, 1, 1});
    auto copy = std::make_shared<Primitive>(*map.entities[0].primitives[0]);
    Brush& brush = std::get<Brush>(copy->data);
    brush.faces[0].tex = {1e-9, 123456789.125, -0.1, 1.0 / 3, 1e17};
    brush.faces[0].points[0].x = 0.30000000000000004;
    map.entities[0].primitives[0] = std::move(copy);
    const std::string text = write_map(map);
    const MapContent again = parse(text);
    check_same(map, again);
    CHECK(text.find("e-") == std::string::npos);
    CHECK(text.find("e+") == std::string::npos);
}

TEST_CASE("Broken structure is an error with a line number", "[map]") {
    for (const char* text : {"{\n\"classname\" \"worldspawn\"\n", "{\n\"classname\" \"worldspawn\n}\n", "{\n}\n}\n", "/* never closed", "hello"}) {
        const auto parsed = parse_map(text, "x.map");
        INFO(text);
        REQUIRE_FALSE(parsed);
        CHECK(parsed.error().where.find("x.map:") == 0);
    }
}

TEST_CASE("One bad block does not hurt its neighbours", "[map]") {
    const std::string text =
        "{\n\"classname\" \"worldspawn\"\n{\n( 0 0 zero ) ( 1 0 0 ) ( 0 1 0 ) a 0 0 0 1 1 0 0 0\n}\n"
        "{\npatchDef2\n{\na\n( 9999999 3 0 0 0 )\n(\n)\n}\n}\n"
        "{\n( 0 0 0 ) ( 1 0 0 ) ( 0 1 0 ) a 0 0 0 1 1 0 0 0\n}\n}\n";
    auto parsed = parse_map(text);
    REQUIRE(parsed);
    CHECK(count_objects(parsed->map).raw_blocks == 2);
    CHECK(count_objects(parsed->map).brushes == 1);
    CHECK(parsed->diagnostics.size() >= 2);
    CHECK(write_map(parsed->map) == text);
}

TEST_CASE("Brush shapes come from their planes", "[map][geometry]") {
    const Brush box = make_box({0, -8, 16}, {64, 8, 32}, 0);
    const BrushShape shape = build_shape(box);
    CHECK(shape.problem == BrushProblem::none);
    CHECK(shape.bounds.min.y == Catch::Approx(-8));
    CHECK(shape.bounds.max.x == Catch::Approx(64));
    REQUIRE(shape.sides.size() == 6);
    for (std::size_t i = 0; i < 6; ++i) {
        CHECK(shape.sides[i].size() == 4);
        const Plane plane = box.faces[i].plane();
        CHECK(plane.distance_to({32, 0, 24}) < 0); // the middle is inside
        for (const Vec3& p : shape.sides[i]) CHECK(std::abs(plane.distance_to(p)) < 1e-6);
    }
    Brush broken = box;
    broken.faces.pop_back();
    CHECK(build_shape(broken).problem == BrushProblem::open);
    broken = box;
    broken.faces.push_back(box.faces[0]);
    CHECK(build_shape(broken).problem == BrushProblem::unused_side);
    broken = box;
    std::swap(broken.faces[0].points[0], broken.faces[0].points[1]); // inside out
    CHECK_FALSE(build_shape(broken).usable());
    broken = box;
    broken.faces[0].points[1] = broken.faces[0].points[0];
    CHECK(build_shape(broken).problem == BrushProblem::bad_plane);
}

TEST_CASE("Generated maps are valid and repeatable", "[map]") {
    const char size = GENERATE('S', 'L');
    const TestMapSpec spec = test_map_size(size);
    const MapContent map = generate_test_map(spec);
    const MapStats stats = count_objects(map);
    CHECK(stats.brushes == spec.brushes);
    CHECK(stats.patches == spec.patches);
    CHECK(stats.entities == spec.entities);
    const auto problems = check_map(map);
    if (!problems.empty()) UNSCOPED_INFO(problems[0].message);
    CHECK(problems.empty());
    const std::string text = write_map(map);
    CHECK(text == write_map(generate_test_map(spec)));
    check_same(map, parse(text));
}

TEST_CASE("The checks find common mistakes", "[map]") {
    MapContent map = parse("{\n\"classname\" \"worldspawn\"\n}\n{\n\"classname\" \"target_relay\"\n\"target\" \"nobody\"\n}\n{\n\"targetname\" \"x\"\n}\n");
    CHECK(check_map(map).size() == 2);
    CHECK(check_map(MapContent{}).size() == 1);
}

TEST_CASE("What a map holds is compared with the limits of the games", "[map][limits]") {
    const auto count = [](const MapContent& map, std::string_view name, const ScriptLoad& load = {}) {
        const auto all = map_numbers(map, load);
        const auto it = std::find_if(all.begin(), all.end(), [&](const MapNumber& n) { return n.name.starts_with(name); });
        REQUIRE(it != all.end());
        return *it;
    };
    const auto many = [](std::string_view keys, int n, bool each = false) {
        std::string text = "{\n\"classname\" \"worldspawn\"\n}\n";
        for (int i = 0; i < n; ++i) text += "{\n" + std::string(keys) + "\n" + (each ? "\"noise\" \"sound/own/s" + std::to_string(i) + ".wav\"\n\"model2\" \"models/own/m" + std::to_string(i) + ".md3\"\n" : "") + "}\n";
        return parse(text);
    };
    const auto errors = [](const MapContent& map) {
        std::vector<MapProblem> out;
        for (const MapProblem& p : check_map(map)) if (p.severity == Severity::error) out.push_back(p);
        return out;
    };
    // Exactly as many as fit, and one more.
    const struct { const char *keys, *name; int most; bool each; } cases[] = {
        {"\"classname\" \"dlight\"", "Lights that move", 15, false},
        {"\"classname\" \"trigger_objective_info\"", "Objective areas", 18, false},
        {"\"classname\" \"team_WOLF_objective\"", "Places in the spawn list", 16, false},
        {"\"classname\" \"info_limbo_camera\"", "Cameras", 32, false},
        {"\"classname\" \"info_train_spline_main\"", "Pieces of curved paths", 512, false},
        {"\"classname\" \"misc_gamemodel\"\n\"model\" \"models/a.md3\"", "Models that only players see", 1024, false},
        {"\"classname\" \"target_relay\"", "Things in the running game", 950, false},
        {"\"classname\" \"target_speaker\"", "Different sounds", 251, true}, // four are of the game
    };
    for (const auto& c : cases) {
        INFO(c.name);
        CHECK(errors(many(c.keys, c.most, c.each)).empty());
        const MapContent over = many(c.keys, c.most + 1, c.each);
        const auto found = errors(over);
        REQUIRE(found.size() == 1);
        CHECK(found[0].message.starts_with(c.name));
        CHECK(found[0].object == over.entities.back().id);
    }
    // What the game frees at once, or never gets, does not count as running.
    for (const char* gone : {"light", "misc_model", "func_group", "info_null", "path_corner_2", "misc_gamemodel"}) {
        INFO(gone);
        CHECK(count(many("\"classname\" \"" + std::string(gone) + "\"", 3), "Things in the running").count == 0);
    }
    CHECK(count(many("\"classname\" \"misc_gamemodel\"\n\"targetname\" \"a\"", 3), "Things in the running").count == 3);
    // Doors of one kind share their sounds, and names of the script count too.
    CHECK(count(many("\"classname\" \"func_door\"\n\"type\" \"1\"", 5), "Different sounds").count == 4 + 11);
    ScriptLoad load;
    load.sounds = {"sound/a.wav", "sound/b.wav"}, load.shaders = {"a", "b"}, load.models = {"models/x.md3"};
    CHECK(count(many("\"classname\" \"target_speaker\"\n\"noise\" \"sound/a.wav\"", 2), "Different sounds", load).count == 4 + 2);
    CHECK(count(many("", 0), "Pictures", load).count == 2);
    // One thing with too many settings, too much text, or one that is too long
    std::string keys = "\"classname\" \"target_relay\"";
    for (int i = 0; i < 62; ++i) keys += "\n\"k" + std::to_string(i) + "\" \"1\"";
    CHECK(errors(many(keys, 1)).empty());
    CHECK(errors(many(keys + "\n\"last\" \"1\"", 1)).size() == 1);
    CHECK(errors(many("\"classname\" \"target_relay\"\n\"message\" \"" + std::string(1023, 'a') + "\"", 1)).empty());
    CHECK(errors(many("\"classname\" \"target_relay\"\n\"message\" \"" + std::string(1024, 'a') + "\"", 1)).size() == 1);
    CHECK(errors(many("\"classname\" \"target_relay\"\n\"a\" \"" + std::string(1000, 'a') + "\"\n\"b\" \"" + std::string(1020, 'a') + "\"", 1)).size() == 1);
}

TEST_CASE("A compiled map with too much for the game is noticed", "[map][limits]") {
    const auto bsp = [](std::int32_t models, std::int32_t lights) {
        std::string data(144, '\0');
        data.replace(0, 4, "IBSP");
        const auto lump = [&](int i, std::int32_t size) { std::memcpy(data.data() + 8 + i * 8 + 4, &size, 4); };
        lump(7, models * 40), lump(14, lights * 128 * 128 * 3);
        data.resize(144 + static_cast<std::size_t>(std::max(models * 40, lights * 128 * 128 * 3)));
        return data;
    };
    CHECK(check_compiled(bsp(512, 256)).empty());
    CHECK(check_compiled(bsp(513, 0)).size() == 1);
    CHECK(check_compiled(bsp(1, 257)).size() == 1);
    CHECK(check_compiled("").empty());
    CHECK(check_compiled(bsp(513, 0).substr(0, 100)).empty());
    std::string lie = bsp(1, 0);
    lie.resize(144); // the parts lie outside of the file
    const std::int32_t huge = 0x7fffffff;
    std::memcpy(lie.data() + 8 + 7 * 8 + 4, &huge, 4);
    CHECK(check_compiled(lie).empty());
}

TEST_CASE("Map files save safely", "[map][save]") {
    TempDir dir;
    dir.write("a.map", test_file("kitchen_sink.map"));
    auto loaded = load_map_file(dir / "a.map");
    REQUIRE(loaded);
    SaveMapOptions options;
    options.file.expected = &loaded->stamp;
    const auto stamp = save_map_file(dir / "a.map", loaded->parsed.map, options);
    REQUIRE(stamp);
    CHECK(*stamp == loaded->stamp);
    dir.write("a.map", "changed by another program");
    CHECK(save_map_file(dir / "a.map", loaded->parsed.map, options).error().code == ErrorCode::conflict);
    CHECK(load_map_file(dir / "a.map").error().where.find("a.map") != std::string::npos);
}
