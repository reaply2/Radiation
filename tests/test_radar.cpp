#include "bots/radar.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/io.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>

using namespace spline;

namespace {

std::string face(Vec3 p, Vec3 q, Vec3 r, const char* texture) {
    char out[300];
    std::snprintf(out, sizeof out, "( %g %g %g ) ( %g %g %g ) ( %g %g %g ) %s 0 0 0 0.5 0.5 0 0 0\n", p.x, p.y, p.z, q.x, q.y, q.z, r.x, r.y, r.z, texture);
    return out;
}
std::string box(Vec3 a, Vec3 b, const char* texture = "a/b") {
    return "{\n" + face({a.x, a.y, b.z}, {a.x, b.y, b.z}, {b.x, a.y, b.z}, texture) + face({a.x, a.y, a.z}, {b.x, a.y, a.z}, {a.x, b.y, a.z}, texture) + face({b.x, a.y, a.z}, {b.x, a.y, b.z}, {b.x, b.y, a.z}, texture) +
           face({a.x, a.y, a.z}, {a.x, b.y, a.z}, {a.x, a.y, b.z}, texture) + face({a.x, b.y, a.z}, {b.x, b.y, a.z}, {a.x, b.y, b.z}, texture) + face({a.x, a.y, a.z}, {a.x, a.y, b.z}, {b.x, a.y, a.z}, texture) + "}\n";
}
// Its top goes from height `west` to height `east`.
std::string ramp(Vec3 a, Vec3 b, double west, double east) {
    const char* t = "a/b";
    return "{\n" + face({a.x, a.y, west}, {a.x, b.y, west}, {b.x, a.y, east}, t) + face({a.x, a.y, a.z}, {b.x, a.y, a.z}, {a.x, b.y, a.z}, t) + face({b.x, a.y, a.z}, {b.x, a.y, a.z + 64}, {b.x, b.y, a.z}, t) +
           face({a.x, a.y, a.z}, {a.x, b.y, a.z}, {a.x, a.y, a.z + 64}, t) + face({a.x, b.y, a.z}, {b.x, b.y, a.z}, {a.x, b.y, a.z + 64}, t) + face({a.x, a.y, a.z}, {a.x, a.y, a.z + 64}, {b.x, a.y, a.z}, t) + "}\n";
}
std::string entity(const std::string& keys, const std::string& brushes = {}) { return "{\n" + keys + brushes + "}\n"; }
std::string point(const char* name, Vec3 at) { return entity("\"classname\" \"" + std::string(name) + "\"\n\"origin\" \"" + std::to_string(at.x) + " " + std::to_string(at.y) + " " + std::to_string(at.z) + "\"\n"); }

// A small town with one of each: a sunken way with a ramp, stairs, a bridge
// over the way, crates, a low wall, a door, a base for each team, an objective.
std::string town() {
    constexpr double sky = 512;
    std::string w = box({-16, -16, sky}, {3088, 3088, sky + 16}, "skies/x");
    for (const auto& [a, b] : {std::pair{Vec3{-16, -16, -200}, Vec3{0, 3088, sky}}, {Vec3{3072, -16, -200}, Vec3{3088, 3088, sky}}, {Vec3{0, -16, -200}, Vec3{3072, 0, sky}}, {Vec3{0, 3072, -200}, Vec3{3072, 3088, sky}}}) w += box(a, b);
    // The ground, with a way of 384 through it that goes down to the east.
    w += box({0, 0, -200}, {3072, 1200, 0}) + box({0, 1584, -200}, {3072, 3072, 0});
    w += box({0, 1200, -200}, {600, 1584, 0}) + ramp({600, 1200, -200}, {1000, 1584, 0}, 0, -128) + box({1000, 1200, -200}, {3072, 1584, -128});
    w += box({1500, 1200, -16}, {1756, 1584, 0}); // the bridge
    // Houses
    for (const auto& [a, b] : {std::pair{Vec3{0, 0, 0}, Vec3{500, 700, sky}}, {Vec3{900, 300, 0}, Vec3{1500, 900, sky}}, {Vec3{2000, 0, 0}, Vec3{2500, 800, sky}}, {Vec3{700, 1900, 0}, Vec3{1300, 2500, sky}}, {Vec3{1700, 1900, 0}, Vec3{2000, 2700, sky}}, {Vec3{0, 2700, 0}, Vec3{900, 3072, sky}}}) w += box(a, b);
    // A higher place with stairs
    w += box({2400, 2200, 0}, {3072, 3072, 160});
    for (int i = 0; i < 10; ++i) w += box({2400.0 - 16 * (10 - i), 2500, 0}, {2400.0 - 16 * (9 - i), 2756, 16.0 * (i + 1)});
    // Things to hide behind
    for (const Vec3 c : {Vec3{1650, 400, 0}, Vec3{1714, 400, 0}, Vec3{1650, 464, 0}, Vec3{200, 2000, 0}, Vec3{300, 2300, 0}, Vec3{2700, 1000, 0}, Vec3{2700, 2500, 160}, Vec3{2200, 1350, -128}}) w += box(c, c + Vec3{64, 64, 64});
    w += box({2100, 1700, 0}, {2900, 1716, 72});
    // A wall with a door
    w += box({1300, 2200, 0}, {1460, 2216, sky}) + box({1540, 2200, 0}, {1700, 2216, sky}) + box({1460, 2200, 128}, {1540, 2216, sky});
    std::string out = entity("\"classname\" \"worldspawn\"\n", w) + entity("\"classname\" \"func_door_rotating\"\n", box({1460, 2204, 0}, {1540, 2212, 128}));
    for (int i = 0; i < 6; ++i) out += point("team_CTF_redspawn", {620.0 + 60 * (i % 3), 100.0 + 70 * (i / 3), 32}) + point("team_CTF_bluespawn", {2600.0 + 70 * (i % 3), 2850.0 + 70 * (i / 3), 192});
    out += entity("\"classname\" \"trigger_objective_info\"\n\"spawnflags\" \"1\"\n\"track\" \"the crates\"\n", box({1540, 250, 0}, {1900, 640, 128}, "common/trigger"));
    // Without an orange zone: ammunition
    out += entity("\"classname\" \"trigger_objective_info\"\n\"spawnflags\" \"35\"\n\"track\" \"a cabinet\"\n", box({100, 1000, 0}, {200, 1100, 128}, "common/trigger"));
    return out;
}

Radar draw(const std::string& text) {
    const auto map = parse_map(text);
    REQUIRE(map);
    JobSystem jobs(4);
    auto made = draw_radar(NavWorld::build(map->map, surface_by_name), map->map, jobs);
    if (!made) FAIL(made.error().text());
    return std::move(*made);
}

struct Pixel {
    int r, g, b, a;
};
Pixel look(const Radar& radar, double x, double y) {
    const double unit = (radar.area.right - radar.area.left) / radar.image.width;
    const auto u = static_cast<std::size_t>((x - radar.area.left) / unit), v = static_cast<std::size_t>((radar.area.top - y) / unit);
    const std::uint8_t* p = radar.image.rgba.data() + (v * static_cast<std::size_t>(radar.image.width) + u) * 4;
    return {p[0], p[1], p[2], p[3]};
}
bool about(Pixel p, int r, int g, int b, int far = 6) { return p.a == 255 && std::abs(p.r - r) <= far && std::abs(p.g - g) <= far && std::abs(p.b - b) <= far; }

} // namespace

TEST_CASE("The radar has the look of Counter-Strike 2", "[radar]") {
    const Radar radar = draw(town());
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) REQUIRE(save_file(path_from_utf8(folder) / "radar_town.png", encode_png(radar.image), {.backups = 0}));
    CHECK(radar.image.width == 1024);
    CHECK(radar.image.height == 1024);
    CHECK(radar.area.right - radar.area.left == radar.area.top - radar.area.bottom);
    CHECK(radar.bases == 2);
    CHECK(radar.objectives == 1);
    // Houses are empty, the ground has a colour for its height, and it is flat.
    CHECK(look(radar, 1200, 600).a == 0);
    CHECK(look(radar, 1000, 2200).a == 0);
    CHECK(about(look(radar, 300, 1700), 71, 77, 81));
    CHECK(about(look(radar, 1200, 1390), 44, 68, 74));
    const Pixel high = look(radar, 2900, 2300);
    CHECK(high.r > high.b + 12); // from blue to brown
    // Crates are grey, and the ground beside them is darker.
    CHECK(about(look(radar, 232, 2032), 137, 137, 137));
    CHECK(look(radar, 262 + 5, 2032).r < 60);
    // The low wall too.
    CHECK(about(look(radar, 2500, 1708), 140, 140, 140, 12));
    // Below the bridge both colours take turns.
    int low = 0, top = 0;
    for (double x = 1520; x < 1740; x += 3) {
        const Pixel p = look(radar, x, 1390);
        (p.r < 50 ? low : top) += 1;
    }
    CHECK(low > 20);
    CHECK(top > 20);
    // Nothing outside
    CHECK(look(radar, -60, 1000).a == 0);
    // A line of its own colour around the base, and one around the objective.
    int green = 0, orange = 0;
    for (std::size_t i = 0; i < radar.image.rgba.size(); i += 4) {
        const std::uint8_t* p = radar.image.rgba.data() + i;
        green += p[1] > 135 && p[0] < 85 && p[2] < 85;
        orange += p[0] > 160 && p[1] < 115 && p[2] < 75;
    }
    CHECK(green > 200);
    CHECK(orange > 200);
    // The area around it
    CHECK(about(look(radar, 300, 1050), 71, 77, 81)); // the cabinet has no zone
}

TEST_CASE("The radar shows the inside of the map, with clean edges", "[radar]") {
    // A room in a box that is far larger, as when a map is sealed by a big hull. The floor outside is lower.
    std::string w = box({-3000, -3000, -300}, {4000, 4000, -284}) + box({0, 0, -16}, {1024, 1024, 0});
    w += box({-8, -8, -16}, {0, 1032, 256}) + box({1024, -8, -16}, {1032, 1032, 256}) + box({0, -8, -16}, {1024, 0, 256}) + box({0, 1024, -16}, {1024, 1032, 256}) + box({-8, -8, 256}, {1032, 1032, 264});
    for (int i = 0; i < 6; ++i) w += box({100.0 + 140 * i, 1016, 0}, {130.0 + 140 * i, 1024, 100}); // pillars that are half in the wall
    w += box({500, 500, 0}, {564, 564, 48}) + box({300, 500, 0}, {304, 504, 256}); // a crate and a post
    // One spawn point is close to the wall.
    const Radar radar = draw(entity("\"classname\" \"worldspawn\"\n", w) + point("team_CTF_redspawn", {20, 200, 32}) + point("team_CTF_bluespawn", {900, 900, 32}));
    if (const char* folder = std::getenv("SPLINE_KEEP_PICTURES")) REQUIRE(save_file(path_from_utf8(folder) / "radar_room.png", encode_png(radar.image), {.backups = 0}));
    CHECK(radar.area.right - radar.area.left < 1300);
    CHECK(look(radar, -40, 512).a == 0);
    CHECK(look(radar, 1060, 512).a == 0);
    CHECK(look(radar, 700, 300).a == 255);
    const Pixel crate = look(radar, 532, 532), beside = look(radar, 115, 1019), post = look(radar, 302, 502);
    CHECK((crate.a == 255 && crate.r == crate.b && crate.r > 95));
    CHECK((beside.r != beside.b || beside.r < 95)); // ground and no grey teeth
    CHECK(post.a == 255);                            // no white speck
}

TEST_CASE("A radar needs a place where players begin", "[radar]") {
    JobSystem jobs(2);
    const auto map = parse_map(entity("\"classname\" \"worldspawn\"\n", box({0, 0, 0}, {512, 512, 16})));
    REQUIRE(map);
    const auto none = draw_radar(NavWorld::build(map->map, surface_by_name), map->map, jobs);
    REQUIRE_FALSE(none);
    CHECK(none.error().text().find("spawn") != std::string::npos);
    CHECK_FALSE(draw_radar(NavWorld::build(MapContent{}, surface_by_name), MapContent{}, jobs));
}

// SPLINE_RADAR_MAP=<map file> SPLINE_KEEP_PICTURES=<folder> spline_tests "[realradar]"
TEST_CASE("A radar of a real map", "[.][realradar]") {
    const char *file = std::getenv("SPLINE_RADAR_MAP"), *folder = std::getenv("SPLINE_KEEP_PICTURES");
    if (!file || !folder) SKIP("Set SPLINE_RADAR_MAP and SPLINE_KEEP_PICTURES.");
    const auto text = read_file(path_from_utf8(file), 256u << 20);
    REQUIRE(text);
    const auto start = std::chrono::steady_clock::now();
    const Radar radar = draw(*text);
    WARN(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() << " s, " << radar.bases << " bases, " << radar.objectives << " objectives, " << radar.area.right - radar.area.left << " units");
    // The originals: ground 23 to 30 of 100, outline 3.5 to 4.4 and cover 1 to 7 of 100 of the ground.
    std::size_t ground = 0, edge = 0, cover = 0;
    const std::uint8_t* p = radar.image.rgba.data();
    for (std::size_t i = 1024; i + 1024 < 1024 * 1024; ++i) {
        if (p[i * 4 + 3] <= 128) continue;
        ++ground;
        for (const std::size_t j : {i - 1, i + 1, i - 1024, i + 1024}) if (p[j * 4 + 3] <= 128) { ++edge; break; }
        const auto [low, high] = std::minmax({p[i * 4], p[i * 4 + 1], p[i * 4 + 2]});
        cover += high - low < 9 && high > 88;
    }
    WARN("ground " << 100.0 * static_cast<double>(ground) / (1024 * 1024) << ", outline " << 100.0 * static_cast<double>(edge) / static_cast<double>(ground) << ", cover " << 100.0 * static_cast<double>(cover) / static_cast<double>(ground));
    REQUIRE(save_file(path_from_utf8(folder) / (path_to_utf8(path_from_utf8(file).stem()) + ".png"), encode_png(radar.image), {.backups = 0}));
}
