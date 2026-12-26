// Roads, tunnels, holes and the other shapes of the ground.
#include "build/blend.h"
#include "map/landscape.h"
#include "map/mesh.h"
#include "map/io.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

using namespace spline;

namespace {

struct Land {
    MapDocument map;
    Land(double size = 2048, double spacing = 64) {
        TerrainSpec spec;
        spec.x1 = spec.y1 = size;
        spec.spacing = spacing;
        spec.texture = "test/grass";
        MapEdit e(map, "Ground");
        REQUIRE(add_terrain(map, e, spec));
        e.commit();
    }
    std::optional<GroundResult> add(const GroundSpec& spec, std::string* error = nullptr) {
        MapEdit e(map, "Shape");
        auto made = add_ground_shape(map, e, spec);
        if (!made) {
            if (error) *error = made.error().text();
            return std::nullopt;
        }
        e.commit();
        return *made;
    }
    // All heights of the ground at a place.
    mutable std::map<std::pair<int, int>, std::vector<std::array<Vec3, 3>>> cells;
    mutable std::uint64_t state = UINT64_MAX;
    std::vector<double> heights(double x, double y) const {
        if (state != map.history().state()) state = map.history().state(), find_triangles();
        std::vector<double> out;
        for (const auto& [a, b, c] : cells[{static_cast<int>(std::floor(x / 64)), static_cast<int>(std::floor(y / 64))}]) {
            const double d = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            if (std::abs(d) < 1e-9) continue;
            const double u = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / d, v = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / d;
            if (u >= 0 && v >= 0 && u + v <= 1) out.push_back(a.z + (b.z - a.z) * u + (c.z - a.z) * v);
        }
        return out;
    }
    void find_triangles() const {
        cells.clear();
        Mesh mesh;
        for (const Entity& e : map.content().entities) {
            if (!is_terrain(e)) continue;
            for (const PrimitivePtr& p : e.primitives) {
                if (!p->patch()) continue;
                mesh.clear();
                build_mesh(*p, mesh);

                for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
                    const auto at = [&](std::size_t k) {
                        const auto& v = mesh.vertices[mesh.indices[i + k]].position;
                        return Vec3{v[0], v[1], v[2]};
                    };
                    const std::array<Vec3, 3> t{at(0), at(1), at(2)};
                    Aabb box;
                    for (const Vec3 q : t) box.add(q);
                    for (int cx = static_cast<int>(std::floor(box.min.x / 64)); cx <= std::floor(box.max.x / 64); ++cx) for (int cy = static_cast<int>(std::floor(box.min.y / 64)); cy <= std::floor(box.max.y / 64); ++cy) cells[{cx, cy}].push_back(t);
                }
            }
        }
    }
    std::vector<BrushShape> walls(const std::vector<ObjectId>& ids) const {
        std::vector<BrushShape> out;
        for (const ObjectId id : primitives_of(map.content(), map, ids)) {
            const auto at = map.locate(id);
            const Brush* b = map.content().entities[at.entity].primitives[at.primitive]->brush();
            REQUIRE(b);
            CHECK((b->faces[0].flags[0] & contents_detail) != 0);
            out.push_back(build_shape(*b));
            CHECK(volume(out.back()) > 1);
        }
        return out;
    }
    // Points that two pieces share have one height.
    void check_joined() const {
        std::map<std::pair<long, long>, double> all;
        for (const Entity& e : map.content().entities) {
            if (!is_terrain(e)) continue;
            for (const PrimitivePtr& p : e.primitives) {
                if (!p->patch() || p->patch()->width < 9) continue;
                for (const PatchPoint& q : p->patch()->points) {
                    const auto [it, fresh] = all.emplace(std::pair(std::lround(q.position.x), std::lround(q.position.y)), q.position.z);
                    CHECK(it->second == q.position.z);
                }
            }
        }
    }
};

GroundSpec shape(GroundShape kind, std::vector<Vec3> points) {
    GroundSpec s;
    s.shape = kind;
    s.points = std::move(points);
    s.wall = "test/wall", s.floor = "test/floor";
    return s;
}

} // namespace

TEST_CASE("Hills, craters and plateaus change the ground and go back with undo", "[ground][landscape]") {
    Land land;
    const std::string before = write_map(land.map.content());
    GroundSpec s = shape(GroundShape::hill, {{1000, 1000, 0}});
    s.width = 800, s.height = 300;
    REQUIRE(land.add(s));
    CHECK(land.heights(1000, 1000).at(0) > 200);
    CHECK(land.heights(100, 100).at(0) == Catch::Approx(0));
    land.check_joined();
    land.map.history().undo();
    CHECK(write_map(land.map.content()) == before);
    s.shape = GroundShape::plateau, s.edge = 200;
    s.paint = "test/rock";
    REQUIRE(land.add(s));
    CHECK(land.heights(1000, 1000).at(0) == Catch::Approx(300));
    CHECK(land.heights(1200, 1000).at(0) == Catch::Approx(300));
    s.shape = GroundShape::crater, s.height = 4000, s.points = {{300, 300, 0}};
    REQUIRE(land.add(s));
    CHECK(land.heights(300, 300).at(0) >= -terrain_depth); // never through the hidden floor
    s.shape = GroundShape::rough, s.height = 40, s.points = {{1500, 400, 0}};
    REQUIRE(land.add(s));
    land.check_joined();
}

TEST_CASE("A road is level across, keeps its ends and gets its own texture", "[ground][landscape]") {
    Land land;
    GroundSpec hill = shape(GroundShape::hill, {{1024, 1024, 0}});
    hill.width = 1200, hill.height = 260;
    REQUIRE(land.add(hill));
    GroundSpec s = shape(GroundShape::road, {{200, 900, 0}, {1024, 1100, 0}, {1850, 900, 0}});
    s.width = 192, s.paint = "test/road", s.even = 0.2;
    REQUIRE(land.add(s));
    land.check_joined();
    for (const Vec3 p : smooth_way(s.points)) {
        if (p.x < 300 || p.x > 1750) continue;
        const double middle = land.heights(p.x, p.y).at(0);
        CHECK(std::abs(land.heights(p.x, p.y + 60).at(0) - middle) < 14);
        CHECK(std::abs(land.heights(p.x, p.y - 60).at(0) - middle) < 14);
    }
    // A second one crosses it, so that three textures meet.
    s.points = {{1000, 200, 0}, {1000, 1800, 0}}, s.paint = "test/mud";
    REQUIRE(land.add(s));
    std::size_t three = 0;
    for (const Entity& e : land.map.content().entities) for (const auto& p : e.primitives) if (p->patch()) if (const auto b = blend_of(*p->patch())) three += b->textures.size() == 2;
    CHECK(three > 0);
    const auto again = parse_map(write_map(land.map.content()));
    REQUIRE(again);
    CHECK(write_map(again->map) == write_map(land.map.content()));
    MapContent copy = again->map;
    const BlendFiles files = prepare_blends(copy, [](const std::string& t) { return BlendSource{"textures/" + t + ".tga", {}}; });
    CHECK(files.notes.empty());
    // Each patch that is left asks for a pair that has a shader.
    std::set<std::string> names;
    for (const Entity& e : copy.entities) {
        const std::string* file = e.find("_indexmap");
        if (!file) continue;
        CHECK(files.pictures.contains(*file));
        names.insert(*e.find("_shader"));
    }
    for (const std::string& n : names) CHECK(files.shader.find("textures/" + n + "\n") != std::string::npos);
    CHECK(files.shader.find("_1to2") != std::string::npos);
    s.points = {{10, 10, 0}, {20, 10, 0}};
    CHECK_FALSE(land.add(s));
}

TEST_CASE("One can walk through a tunnel, and the ground around it stays closed", "[ground][landscape][tunnel]") {
    const double spacing = GENERATE(32.0, 64.0, 128.0);
    const bool level = GENERATE(false, true), round = GENERATE(false, true), bent = GENERATE(false, true), above = GENERATE(false, true);
    CAPTURE(spacing, level, round, bent, above);
    Land land(3072, spacing);
    if (!level) {
        GroundSpec hill = shape(GroundShape::hill, {{1536, 1536, 0}});
        hill.width = 2000, hill.height = 500;
        REQUIRE(land.add(hill));
    }
    GroundSpec s = shape(GroundShape::tunnel, bent ? std::vector<Vec3>{{300, 1300, 0}, {1500, 1700, 0}, {2800, 1400, 0}} : std::vector<Vec3>{{300, 1336, 0}, {2800, 1700, 0}});
    s.width = 160, s.height = 128, s.round = round, s.paint = "test/road", s.above = above;
    if (above) s.rock_paint = "test/rock";
    const auto made = land.add(s);
    REQUIRE(made);
    const auto walls = land.walls({made->objects[0]});
    struct Solid { Aabb box; Brush hull; };
    std::vector<Solid> solids;
    for (const BrushShape& w : walls) {
        const auto corners = corners_of(w);
        Aabb box;
        for (const Vec3 c : corners) box.add(c);
        const auto hull = make_hull(corners, 0, FaceFormat::quake);
        REQUIRE(hull);
        solids.push_back({box, *hull});
    }
    REQUIRE(walls.size() >= 4);
    if (above && level) {
        // The floor stays where the ground was, and there is rock over it.
        for (const Solid& w : solids) CHECK(w.box.min.z >= -17);
        const Vec3 middle = smooth_way(s.points, 16)[smooth_way(s.points, 16).size() / 2];
        CHECK(land.heights(middle.x, middle.y).back() > 128 + 24 + 60);
        CHECK(land.heights(100, 100).back() == 0);
    }
    CHECK(made->objects.size() > 1); // lamps
    land.check_joined();
    // Down the middle and near both sides: something to stand on, and room for a player.
    std::vector<Vec3> way = smooth_way(s.points, 16);
    double before = 0;
    std::size_t blocked = 0, nothing = 0, jumps = 0;
    for (std::size_t i = 1; i + 1 < way.size(); ++i) {
        const Vec3 along = normalized(Vec3{way[i + 1].x - way[i - 1].x, way[i + 1].y - way[i - 1].y, 0}), left{-along.y, along.x, 0};
        for (const double off : {0.0, 50.0, -50.0}) {
            const Vec3 p = way[i] + left * off;
            std::vector<double> floors = land.heights(p.x, p.y);
            // Top sides of the walls that hold this place.
            std::vector<double> below;
            for (const auto& [box, hull] : solids) {
                if (p.x < box.min.x || p.x > box.max.x || p.y < box.min.y || p.y > box.max.y) continue;
                // The span of the solid on the vertical line through the place.
                double low = -1e30, high = 1e30;
                {
                    for (const Face& f : hull.faces) {
                        const Plane plane = f.plane();
                        const double side = plane.dist - plane.normal.x * p.x - plane.normal.y * p.y;
                        if (std::abs(plane.normal.z) < 1e-9) {
                            if (side < -0.1) low = 1e30; // exactly between two pieces is fine
                        } else if (plane.normal.z > 0) high = std::min(high, side / plane.normal.z);
                        else low = std::max(low, side / plane.normal.z);
                    }
                }
                if (low >= high) continue;
                floors.push_back(high), below.push_back(low);
            }
            // Where the feet can be: the lowest floor near the last one.
            double feet = -1e30;
            for (const double z : floors) if (off == 0.0 && i == 1 ? true : std::abs(z - before) < 24) feet = std::max(feet, z);
            if (feet < -1e29) {
                // A place exactly between two pieces belongs to neither of them here.
                ++nothing;
                std::string all;
                for (const double z : floors) all += std::to_string(z) + " ";
                UNSCOPED_INFO("nothing at " << p.x << " " << p.y << " off " << off << " before " << before << ": " << all);
                continue;
            }
            if (off == 0.0) {
                if (i > 1 && std::abs(feet - before) > 18) ++jumps, UNSCOPED_INFO("jump at " << p.x << " " << p.y << " from " << before << " to " << feet);
                before = feet;
            }
            for (const double z : floors) if (z > feet + 19 && z < feet + 72) ++blocked;
            for (const double z : below) if (z > feet + 1 && z < feet + 60) ++blocked;
        }
    }
    CHECK(nothing == 0);
    CHECK(jumps == 0);
    CHECK(blocked == 0);
    // Seen from above, only the tunnel itself may stand where ground is missing.
    std::size_t open = 0;
    for (double x = 5; x < 3072; x += 23) {
        for (double y = 1000; y < 2000; y += 11) {
            if (!land.heights(x + 0.3, y + 0.3).empty()) continue;
            // Inside the outline of the tunnel, seen from above.
            const bool roofed = std::any_of(solids.begin(), solids.end(), [&](const Solid& one) {
                return std::all_of(one.hull.faces.begin(), one.hull.faces.end(), [&](const Face& f) { return std::abs(f.plane().normal.z) > 0.01 || f.plane().distance_to({x + 0.3, y + 0.3, 0}) < 0.5; });
            });
            if (!roofed) ++open, UNSCOPED_INFO("open at " << x << " " << y);
        }
    }
    CHECK(open == 0);
}

TEST_CASE("Tunnels that cannot work say why", "[ground][landscape]") {
    Land land;
    std::string error;
    CHECK_FALSE(land.add(shape(GroundShape::tunnel, {{800, 1000, 0}, {1200, 1000, 0}}), &error));
    CHECK(error.find("not enough ground") != std::string::npos);
    GroundSpec low = shape(GroundShape::tunnel, {{800, 1000, 0}, {1200, 1000, 0}});
    low.above = true;
    CHECK_FALSE(land.add(low, &error));
    CHECK(error.find("too short") != std::string::npos);
    GroundSpec s = shape(GroundShape::tunnel, {{100, 1000, 0}, {1900, 1000, 0}});
    s.height = 40;
    CHECK_FALSE(land.add(s, &error));
    s.height = 128, s.deeper = 600;
    CHECK_FALSE(land.add(s, &error));
    CHECK(land.map.history().position() == 1);
}

TEST_CASE("Holes have walls and a floor, or leave room for a cellar", "[ground][landscape]") {
    Land land;
    GroundSpec s = shape(GroundShape::hole, {{1000, 1000, 0}});
    s.width = 300, s.height = 120, s.round = false;
    const auto square = land.add(s);
    REQUIRE(square);
    CHECK(land.heights(1000, 1000).empty());
    CHECK(land.heights(1149, 1149).empty());
    CHECK(land.heights(1151, 1000).size() >= 1);
    CHECK(land.walls(square->objects).size() == 13);
    s.points = {{400, 400, 0}}, s.round = true;
    const auto round = land.add(s);
    REQUIRE(round);
    CHECK(land.heights(400, 400).empty());
    CHECK(land.walls(round->objects).size() == 25);
    s.points = {{1500, 400, 0}}, s.round = false, s.lined = false;
    const auto bare = land.add(s);
    REQUIRE(bare);
    CHECK(bare->objects.empty());
    s.lined = true, s.height = 400;
    CHECK_FALSE(land.add(s));
}

TEST_CASE("Finer ground has the same shape, and steep places get their texture", "[ground][landscape]") {
    Land land(1024, 64);
    GroundSpec hill = shape(GroundShape::hill, {{500, 500, 0}});
    hill.width = 700, hill.height = 400, hill.paint = "test/mud";
    REQUIRE(land.add(hill));
    std::vector<double> before;
    for (double x = 20; x < 1000; x += 64) before.push_back(land.heights(x, 480).at(0));
    {
        MapEdit e(land.map, "Finer");
        REQUIRE(refine_ground(land.map, e));
        e.commit();
    }
    std::size_t i = 0;
    for (double x = 20; x < 1000; x += 64) CHECK(std::abs(land.heights(x, 480).at(0) - before[i++]) < 4);
    land.check_joined();
    MapEdit e(land.map, "Steep");
    const auto count = paint_steep(land.map, e, 40, "test/rock");
    REQUIRE(count);
    CHECK(*count > 20);
    CHECK(*count < 700);
}
