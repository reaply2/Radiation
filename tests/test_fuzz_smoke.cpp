// A short, repeatable fuzz run on every platform. The real fuzzers are in fuzz/.
#include "core/platform.h"
#include "fuzz/bot_checks.h"
#include "fuzz/checks.h"
#include "fuzz/script_checks.h"
#include "map/generate.h"
#include "model_builder.h"
#include "temp_dir.h"
#include "vfs/pk3_writer.h"

#include <catch2/catch_test_macros.hpp>

#include <random>

using namespace spline;

namespace {
std::string mutate(std::string data, std::mt19937& random, std::string_view alphabet) {
    const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(random()) % n; };
    for (std::size_t n = 1 + pick(6); n > 0 && !data.empty(); --n) {
        const std::size_t at = pick(data.size());
        const std::size_t length = std::min(data.size() - at, 1 + pick(40));
        const char c = alphabet.empty() ? static_cast<char>(random()) : alphabet[pick(alphabet.size())];
        switch (pick(5)) {
        case 0: data[at] = c; break;
        case 1: data.insert(at, 1, c); break;
        case 2: data.erase(at, length); break;
        case 3: data.insert(pick(data.size()), data.substr(at, length)); break;
        case 4: data.resize(pick(20) == 0 ? at : data.size()); break;
        }
    }
    return data;
}
} // namespace

TEST_CASE("Damaged maps never crash or change meaning", "[fuzz]") {
    const std::string seeds[] = {*read_file(path_from_utf8(SPLINE_TEST_DATA "/kitchen_sink.map"), 1 << 20),
                                 write_map(generate_test_map({3, 1, 4, 9}))};
    std::mt19937 random(12345);
    for (int i = 0; i < 6000; ++i) {
        fuzz::check_map_text(mutate(seeds[i % 2], random, "{}()\"\n\r;#/* \t0-.9ab$[]\\"));
    }
    SUCCEED();
}

TEST_CASE("Damaged archives never crash", "[fuzz]") {
    TempDir dir;
    Pk3Writer writer;
    REQUIRE(writer.add("scripts/a.shader", std::string(3000, 'x')));
    REQUIRE(writer.add("b.txt", "hello"));
    const std::string seed = writer.finish();
    std::mt19937 random(54321);
    for (int i = 0; i < 1500; ++i) {
        dir.write("x.pk3", mutate(seed, random, {}));
        fuzz::check_pk3_file(dir / "x.pk3");
    }
    SUCCEED();
}

TEST_CASE("Damaged images, models and shader scripts never crash", "[fuzz]") {
    std::string packed(18, '\0');
    packed[2] = 10, packed[12] = 20, packed[14] = 10, packed[16] = 24;
    for (int i = 0; i < 4; ++i) packed += "\xB1" "abc";
    const std::string seeds[] = {make_model(false), make_model(true), encode_png({8, 8, std::vector<std::uint8_t>(256, 90), false}), packed,
                                 "textures/a\n{\n\tqer_trans 0.5\n\t{\n\t\tmap a.tga\n\t\ttcMod scale 1 2\n\t\tblendFunc add\n\t}\n}\n"};
    std::mt19937 random(777);
    for (int i = 0; i < 10000; ++i) fuzz::check_asset(mutate(seeds[i % 5], random, i % 5 == 4 ? "{}\"\n/* .1a" : ""));
    SUCCEED();
}

TEST_CASE("Damaged scripts never crash or change", "[fuzz][script]") {
    const std::string seeds[] = {"// top\ngame_manager\n{\n\tspawn\n\t{\n\t\twait 50 // side\n\t\tset {\n origin \"0 0 8\"\n }\n\t\taccum 1 abort_if_equal 2\n\t}\n\ttrigger a\n\t{\n\t\ttrigger self b\n\t}\n\ttrigger b\n\t{\n\t\tplayanim 1 20 looping 100\n\t}\n}\n",
                                 "a { activate axis { wm_announce \"x \\\"y\\\" z\"\n followspline accum 1 s 10 wait\n } /* c */ pain 50 { }\n}\nentity b{\n}"};
    std::mt19937 random(777);
    for (int i = 0; i < 3000; ++i) fuzz::check_script_text(mutate(seeds[i % 2], random, "{}()\"\n\r;#/* \t0-.9ab$[]\\\x85"));
    SUCCEED();
}

TEST_CASE("Damaged bot files never crash or change", "[fuzz][bots]") {
    NavMap nav;
    for (std::uint32_t i = 1; i <= 6; ++i) {
        auto w = std::make_shared<Waypoint>();
        w->id = i;
        w->position[0] = static_cast<float>(i) * 100;
        w->flags = NavFlags{1} << (i * 9);
        w->name = i == 3 ? "door" : "";
        w->links = {i % 6 + 1};
        nav.points.push_back(w);
    }
    const std::string seeds[] = {*write_way(nav, 8), *write_way(nav, 9), *write_way_csv(nav),
                                 "// top\nglobal MapGoals =\n{\n\tDEFEND_a =\n\t{\n\t\tAimVectors = { Vec3(1, 0, 0), },\n\t\tGoalType = \"DEFEND\", // x\n\t\tPosition = Vec3(1.5, -2, 3),\n\t},\n\tVersion = 1,\n};\n",
                                 "// >>> SplineEditor: x\nglobal SplineBots = { };\n// <<< SplineEditor\nglobal OnMapLoad = function()\n{\n\tSplineBots.OnMapLoad(); // SplineEditor\n\tOnTrigger( \"a \\\"b\", X.y );\n};\n"};
    std::mt19937 random(777);
    for (int i = 0; i < 20000; ++i) fuzz::check_bot_file(mutate(seeds[i % 5], random, i % 5 > 1 ? "{}()\"\n\r;,=/* \t0-.9ab" : ""));
    SUCCEED();
}
