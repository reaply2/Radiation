// Maps of real places. All data here is made up.
#include "build/place_fetch.h"
#include "core/file_io.h"
#include "core/platform.h"
#include "map/check.h"
#include "map/io.h"
#include "map/place.h"
#include "vfs/raster.h"

#include "place_data.h"
#include "temp_dir.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <bit>
#include <chrono>
#include <random>
#include <set>

using namespace spline;
using Catch::Approx;

namespace {

PlaceSpec usual() {
    PlaceSpec s;
    s.look = {.ground = "t/grass", .steep = "t/rock", .road = "t/road", .path = "t/path", .paved = "t/paved", .field = "t/field", .sand = "t/sand", .rail = "t/rail", .walls = {"t/wall1", "t/wall2"}, .roof = "t/roof", .tiles = "t/tiles", .stone = "t/stone", .wood = "t/wood", .hedge = "t/hedge", .floor = "t/floor", .inside = "t/inside", .windows = {{"t/window", 0.25, 0, 0.75, 0.6}}, .doors = {{"t/door"}}, .water = "t/water", .sky = "t/sky"};
    s.plants = {{"models/spline/oak_1.md3", 200}, {"models/spline/bush_1.md3", 90, LandPlant::Place::meadow}};
    return s;
}
struct Made {
    MapDocument map;
    PlaceResult result;
    explicit Made(const PlaceData& data, const PlaceSpec& spec) {
        MapEdit e(map, "Place");
        auto made = make_place(map, e, data, spec);
        INFO((made ? "" : made.error().message));
        REQUIRE(made);
        result = *made;
        e.commit();
    }
    const Entity* named(std::string_view name) const {
        for (const Entity& e : map.content().entities) if (const std::string* n = e.find("_name"); n && *n == name) return &e;
        return nullptr;
    }
};
Aabb box_of(const Entity& e) {
    Aabb b;
    for (const PrimitivePtr& p : e.primitives) if (const Aabb one = bounds_of(*p); !one.empty()) b.add(one.min), b.add(one.max);
    return b;
}

// ---- A TIFF writer for the tests
struct TiffMaker {
    bool big = false;
    int packing = 1, predictor = 1, format = 3, bits = 32, tile = 0;
    std::string put(std::uint64_t v, int size) const {
        std::string s;
        for (int i = 0; i < size; ++i) s += static_cast<char>(v >> (8 * (big ? size - 1 - i : i)));
        return s;
    }
    static std::string stored(const std::string& data) { // zlib without compression
        std::string out = "\x78\x01";
        std::uint32_t a = 1, b = 0;
        for (const char c : data) a = (a + static_cast<std::uint8_t>(c)) % 65521, b = (b + a) % 65521;
        for (std::size_t at = 0; at < data.size(); at += 60000) {
            const auto n = static_cast<unsigned>(std::min<std::size_t>(60000, data.size() - at));
            out += static_cast<char>(at + n == data.size());
            for (const unsigned v : {n, ~n}) out += static_cast<char>(v), out += static_cast<char>(v >> 8);
            out += data.substr(at, n);
        }
        for (const std::uint32_t v : {b, a}) out += static_cast<char>(v >> 8), out += static_cast<char>(v);
        return out;
    }
    static std::string lzw(const std::string& data) {
        std::string out;
        std::uint32_t bits = 0;
        int have = 0, width = 9;
        const auto code = [&](unsigned c) {
            bits = (bits << width) | c, have += width;
            while (have >= 8) out += static_cast<char>(bits >> (have - 8)), have -= 8;
        };
        std::map<std::string, unsigned> table;
        unsigned next = 258;
        const auto reset = [&] { table.clear(), next = 258; };
        code(256);
        std::string w;
        const auto number = [&](const std::string& s) { return s.size() == 1 ? static_cast<std::uint8_t>(s[0]) : table[s]; };
        for (const char c : data) {
            if (w.empty() || table.contains(w + c)) { w += c; continue; }
            code(number(w));
            table[w + c] = next++;
            if (next == 4094) { code(256), reset(), width = 9; }
            else width = next + 1 > 2048 ? 12 : next + 1 > 1024 ? 11 : next + 1 > 512 ? 10 : 9;
            w = c;
        }
        code(number(w)), ++next;
        width = next + 1 > 2048 ? 12 : next + 1 > 1024 ? 11 : next + 1 > 512 ? 10 : 9;
        code(257);
        if (have) out += static_cast<char>(bits << (8 - have));
        return out;
    }
    std::string make(const Raster& r) const {
        const int size = bits / 8, pw = tile ? tile : r.width, ph = tile ? tile : 7;
        std::vector<std::string> parts;
        for (int top = 0; top < r.height; top += ph) for (int left = 0; left < r.width; left += pw) {
            std::string part;
            for (int y = top; y < (tile ? top + ph : std::min(top + ph, r.height)); ++y) {
                std::string row;
                std::uint64_t before = 0;
                for (int x = left; x < left + pw; ++x) {
                    const float f = x < r.width && y < r.height ? r.values[static_cast<std::size_t>(y * r.width + x)] : 0.0f;
                    std::uint64_t v = format == 3 ? (size == 4 ? std::bit_cast<std::uint32_t>(f) : std::bit_cast<std::uint64_t>(static_cast<double>(f))) : static_cast<std::uint64_t>(static_cast<std::int64_t>(f));
                    const std::uint64_t mine = v;
                    if (predictor == 2) v -= before, before = mine;
                    row += put(v, size);
                }
                if (predictor == 3) {
                    std::string sorted;
                    for (int b = 0; b < size; ++b) for (int x = 0; x < pw; ++x) sorted += row[static_cast<std::size_t>(x * size + (big ? b : size - 1 - b))];
                    for (std::size_t i = sorted.size() - 1; i > 0; --i) sorted[i] = static_cast<char>(sorted[i] - sorted[i - 1]);
                    row = sorted;
                }
                part += row;
            }
            parts.push_back(packing == 8 ? stored(part) : packing == 5 ? lzw(part) : part);
        }
        std::string body, offsets, sizes;
        for (const std::string& p : parts) offsets += put(8 + body.size(), 4), sizes += put(p.size(), 4), body += p;
        struct Tag { int id, type; std::string data; };
        const auto n = [&](int v) { return put(static_cast<std::uint64_t>(v), 2); };
        const auto d = [&](std::initializer_list<double> l) { std::string s; for (const double v : l) s += put(std::bit_cast<std::uint64_t>(v), 8); return s; };
        std::vector<Tag> tags{{256, 3, n(r.width)}, {257, 3, n(r.height)}, {258, 3, n(bits)}, {259, 3, n(packing)}, {277, 3, n(1)}, {317, 3, n(predictor)}, {339, 3, n(format)}, {33550, 12, d({r.step_x, r.step_y, 0})}, {33922, 12, d({0, 0, 0, r.left, r.top, 0})},
                              {34735, 3, n(1) + n(1) + n(0) + n(2) + n(1024) + n(0) + n(1) + n(r.epsg == 4326 ? 2 : 1) + n(r.epsg == 4326 ? 2048 : 3072) + n(0) + n(1) + n(r.epsg)}, {42113, 2, std::string("-9999") + '\0'}};
        if (tile) tags.push_back({322, 3, n(tile)}), tags.push_back({323, 3, n(tile)}), tags.push_back({324, 4, offsets}), tags.push_back({325, 4, sizes});
        else tags.push_back({278, 3, n(ph)}), tags.push_back({273, 4, offsets}), tags.push_back({279, 4, sizes});
        std::string list = put(tags.size(), 2), more;
        const std::size_t list_at = 8 + body.size(), more_at = list_at + 2 + tags.size() * 12 + 4;
        for (Tag t : tags) {
            const int one = t.type == 3 ? 2 : t.type == 4 ? 4 : t.type == 12 ? 8 : 1;
            list += put(static_cast<std::uint64_t>(t.id), 2) + put(static_cast<std::uint64_t>(t.type), 2) + put(t.data.size() / static_cast<std::size_t>(one), 4);
            if (t.data.size() <= 4) t.data.resize(4), list += t.data;
            else list += put(more_at + more.size(), 4), more += t.data;
        }
        return std::string(big ? "MM" : "II") + put(42, 2) + put(list_at, 4) + body + list + put(0, 4) + more;
    }
};
Raster hills(int w, int h) {
    Raster r;
    r.width = w, r.height = h, r.left = 5.25, r.top = 47.5, r.step_x = r.step_y = 0.0001, r.epsg = 4326;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) r.values.push_back(static_cast<float>(std::round(200 + 40 * std::sin(x * 0.2) + 30 * std::cos(y * 0.13) - 180 * (x == 3))));
    return r;
}

} // namespace

TEST_CASE("Coordinate systems are right to the metre", "[place]") {
    // The Eiffel tower in UTM zone 31.
    const GeoPoint tower{2.2945, 48.8582};
    const GeoXY m = from_degrees(tower, 32631);
    CHECK(m.x == Approx(448252).margin(3));
    CHECK(m.y == Approx(5411933).margin(3));
    for (const int epsg : {4326, 3857, 32631, 25832, 26918, 32733}) {
        INFO(epsg);
        const GeoPoint p{epsg == 26918 ? -74.01 : epsg == 32733 ? 18.42 : 7.1, epsg == 26918 ? 40.7 : epsg == 32733 ? -33.92 : 51.3}, q = to_degrees(from_degrees(p, epsg), epsg);
        CHECK(std::abs(q.lon - p.lon) < 1e-8);
        CHECK(std::abs(q.lat - p.lat) < 1e-8);
        // The scale of the local frame against UTM, which is 0.9996 to 1.001.
        if (epsg > 20000) {
            const LocalFrame frame(p);
            const GeoXY a = from_degrees(p, epsg), b = from_degrees(frame.to_degrees({700, 700}), epsg);
            CHECK(std::hypot(b.x - a.x, b.y - a.y) == Approx(700 * std::sqrt(2.0)).epsilon(0.0015));
        }
    }
    CHECK_FALSE(knows_epsg(27700));
    CHECK(read_coordinates("49.3056, -1.2437")->lon == Approx(-1.2437));
    CHECK(read_coordinates("https://www.openstreetmap.org/#map=16/49.3056/-1.2437")->lat == Approx(49.3056));
    CHECK(read_coordinates("https://www.google.com/maps/place/Carentan/@49.3056,-1.2437,15z")->lon == Approx(-1.2437));
    CHECK(read_coordinates("33.9 S 18.4 E")->lat == Approx(-33.9));
    CHECK(read_coordinates("40.7 N, 74.0 W")->lon == Approx(-74.0));
    CHECK_FALSE(read_coordinates("Main Street 12, 4500 Somewhere"));
    CHECK_FALSE(read_coordinates("Carentan"));
    CHECK_FALSE(read_coordinates("95.0, 10"));
}

TEST_CASE("Heights from GeoTIFF and ASCII grids", "[place][raster]") {
    const Raster r = hills(70, 50);
    for (const bool big : {false, true}) for (const int packing : {1, 5, 8}) for (const int tile : {0, 32}) for (const int kind : {0, 1, 2, 3, 4}) {
        TiffMaker t;
        t.big = big, t.packing = packing, t.tile = tile;
        if (kind == 1) t.format = 2, t.bits = 16, t.predictor = 2;
        if (kind == 2) t.predictor = 3;
        if (kind == 3) t.bits = 64;
        if (kind == 4) t.format = 2, t.bits = 32;
        INFO(big << packing << " " << tile << " " << kind);
        const auto back = read_raster(t.make(r));
        REQUIRE(back);
        CHECK(back->width == 70);
        CHECK(back->epsg == 4326);
        CHECK(back->left == Approx(5.25));
        CHECK(back->step_y == Approx(0.0001));
        CHECK(back->values == r.values);
    }
    const auto grid = read_raster("ncols 3\nnrows 2\nxllcorner 100\nyllcorner 200\ncellsize 10\nNODATA_value -9999\n1 2 3\n4 -9999 6\n");
    REQUIRE(grid);
    CHECK(grid->top == 220);
    CHECK(grid->values[3] == 4);
    CHECK(std::isnan(grid->values[4]));
    CHECK_FALSE(read_raster(""));
    CHECK_FALSE(read_raster("ncols 90000\nnrows 90000\ncellsize 1\n1 2 3"));
    // Damaged files give an error or wrong heights, but never a crash.
    std::mt19937 engine(4);
    for (const int packing : {1, 5, 8}) {
        TiffMaker t;
        t.packing = packing, t.predictor = 3;
        const std::string good = t.make(r);
        for (int i = 0; i < 1500; ++i) {
            std::string bad = good;
            for (int k = 0; k < 1 + i % 6; ++k) bad[i % 2 ? bad.size() - 1 - engine() % 700 : engine() % bad.size()] = static_cast<char>(engine());
            if (i % 7 == 0) bad.resize(engine() % bad.size());
            static_cast<void>(read_raster(bad));
        }
    }
}

TEST_CASE("Pictures with heights of web maps land at the right place", "[place]") {
    const GeoPoint middle{5.5, 47.25};
    const TileSpan span = tiles_around(middle, 300);
    CHECK(span.zoom == 15);
    CHECK(span.count() <= 25);
    std::vector<std::optional<Image>> tiles;
    const double size = 2 * 6378137.0 * 3.14159265358979 / 32768;
    const LocalFrame frame(middle);
    for (int y = span.y0; y <= span.y1; ++y) for (int x = span.x0; x <= span.x1; ++x) {
        Image i;
        i.width = i.height = 256;
        for (int py = 0; py < 256; ++py) for (int px = 0; px < 256; ++px) {
            const GeoPoint p = to_degrees({-size * 16384 + (x + (px + 0.5) / 256) * size, size * 16384 - (y + (py + 0.5) / 256) * size}, 3857);
            const double v = town_height(frame.to_metres(p)) + 32768;
            i.rgba.insert(i.rgba.end(), {static_cast<std::uint8_t>(v / 256), static_cast<std::uint8_t>(std::fmod(v, 256)), static_cast<std::uint8_t>((v - std::floor(v)) * 256), 255});
        }
        tiles.push_back(i);
    }
    const auto r = heights_from_tiles(span, tiles);
    REQUIRE(r);
    const HeightField field(*r);
    for (const GeoXY m : {GeoXY{0, 0}, GeoXY{-250, 100}, GeoXY{222, -280}}) CHECK(field.at(frame.to_degrees(m)).value() == Approx(town_height(m)).margin(0.03));
    CHECK_FALSE(heights_from_tiles(span, {}));
    CHECK(tiles_around(middle, 3000).zoom < 15);
}

TEST_CASE("Outlines become convex pieces of the same size", "[place][polygon]") {
    std::mt19937 engine(9);
    int empty = 0;
    for (int n = 0; n < 400; ++n) {
        // Stars with a hole are simple shapes, and as concave as it gets.
        std::vector<Ring> shape(n % 3 ? 1 : 2);
        const int corners = 3 + static_cast<int>(engine() % 30);
        for (int i = 0; i < corners; ++i) {
            const double r = 300 + engine() % 900, a = 6.283185 * i / corners;
            shape[0].push_back({std::round(r * std::cos(a)), std::round(r * std::sin(a))});
        }
        if (shape.size() > 1) shape[1] = {{-40, -40}, {-40, 40}, {50, 30}, {40, -50}};
        shape[0] = simplified(shape[0], 0);
        if (corners < 5) shape.resize(1);
        const auto parts = convex_parts(shape);
        if (parts.empty()) { ++empty; continue; }
        double sum = 0;
        for (const Ring& p : parts) { sum += area_of(p); CHECK(area_of(hull_of(p)) == Approx(area_of(p))); }
        const double holes = shape.size() > 1 ? std::abs(area_of(shape[1])) : 0;
        CHECK(sum == Approx(std::abs(area_of(shape[0])) - holes).epsilon(0.002));
        CHECK(parts.size() <= static_cast<std::size_t>(corners) + 8);
    }
    CHECK(empty < 8);
    CHECK(convex_parts({{{0, 0}, {10, 0}, {10, 10}, {0, 10}}}).size() == 1);
    const auto in = inset({{0, 0}, {100, 0}, {100, 60}, {0, 60}}, 8);
    REQUIRE(in);
    CHECK(area_of(*in) == Approx(84 * 44));
    CHECK_FALSE(inset({{0, 0}, {100, 0}, {100, 12}, {0, 12}}, 8));
}

TEST_CASE("A real place has the right size, at the right spot", "[place][make]") {
    for (const double turn : {0.0, 0.35}) for (const double scale : {39.37, 24.0}) {
        INFO(turn << " " << scale);
        const PlaceData data = town(turn);
        REQUIRE(data.things.size() == 20);
        PlaceSpec s = usual();
        s.scale = scale, s.middle = {512, -256, 128}, s.smooth = 0;
        s.turn = straight_turn(data);
        CHECK(s.turn == Approx(-turn * 180 / 3.14159265).margin(1.5));
        const Made made(data, s);
        CHECK(made.result.buildings == 7);
        CHECK(made.result.left_out == 0);
        CHECK(made.result.open == 3);
        CHECK(made.result.wet);
        CHECK(made.result.trees > 20);
        // The church stands from (40,20) to (80,55) and is 25 metres high.
        const Entity* church = made.named("Church");
        REQUIRE(church);
        const Aabb box = box_of(*church);
        const double error = 0.35 * scale; // tidying up may move a corner by 0.3 metres
        CHECK(box.min.x == Approx(512 + 40 * scale).margin(error + turn * 70));
        CHECK(box.max.x == Approx(512 + 80 * scale).margin(error + turn * 70));
        CHECK(box.max.y == Approx(-256 + 55 * scale).margin(error + turn * 70));
        CHECK(made.named("Old Mill"));
        // The ground, compared with the real heights far away from streets, water and houses.
        const GroundHeight ground(made.map.content());
        const PlaceFrame frame(data, s);
        const LocalFrame local(data.middle);
        for (const GeoXY m : {GeoXY{-20, 110}, GeoXY{120, 100}, GeoXY{-10, 100}, GeoXY{-10, -110}, GeoXY{-120, -110}}) {
            const double c = std::cos(turn), n = std::sin(turn);
            const GeoXY t{m.x * c - m.y * n, m.x * n + m.y * c};
            const Flat p = frame.to_map(local.to_degrees(t));
            CHECK(ground.at(p.x, p.y).value_or(-1e9) == Approx(128 + (town_height(t) - town_height({0, 0})) * scale).margin(0.15 * scale + 1));
        }
        for (const MapProblem& p : check_map(made.map.content())) { INFO(p.message); CHECK(p.severity != Severity::error); }
        std::size_t brushes = 0;
        for (const Entity& e : made.map.content().entities) for (const PrimitivePtr& p : e.primitives) if (p->brush()) {
            ++brushes;
            CHECK(build_shape(*p->brush()).problem == BrushProblem::none);
        }
        CHECK(brushes >= made.result.brushes);
        CHECK(brushes < 700);
        // Written and read again it is the same.
        const std::string text = write_map(made.map.content());
        const auto again = parse_map(text);
        REQUIRE(again);
        CHECK(write_map(again->map) == text);
        // Bases are on the street.
        CHECK(std::abs(made.result.bases[0].x - made.result.bases[1].x) > 150 * scale);
    }
}

TEST_CASE("Settings of a real place are followed, and odd ones refused", "[place][make]") {
    const PlaceData data = town();
    PlaceSpec s = usual();
    s.buildings = s.roads = s.water = s.barriers = false, s.growth = 0, s.plants.clear();
    {
        const Made made(data, s);
        CHECK(made.result.buildings == 0);
        CHECK(made.result.brushes == 0);
        CHECK(made.result.trees == 0);
        CHECK_FALSE(made.result.wet);
    }
    s = usual(), s.most = 2, s.open = 0, s.east = 40, s.windows = false;
    {
        const Made made(data, s);
        CHECK(made.result.buildings == 2);
        CHECK(made.result.left_out > 0);
    }
    s = usual(), s.width = 2000;
    CHECK_FALSE(place_problem(s).empty());
    s = usual(), s.width = std::nan("");
    CHECK_FALSE(place_problem(s).empty());
    // Without heights the ground is level, and the rest still stands on it.
    PlaceData level = data;
    level.heights = {};
    CHECK(Made(level, usual()).result.flat);
    PlaceData none;
    none.middle = {0, 0};
    CHECK(Made(none, usual()).result.buildings == 0);
}

TEST_CASE("GeoJSON of QGIS is read, also without tags and in metres", "[place]") {
    const auto tagged = read_geojson(R"({"type":"FeatureCollection","crs":{"type":"name","properties":{"name":"urn:ogc:def:crs:OGC:1.3:CRS84"}},"features":[
        {"type":"Feature","properties":{"osm_id":"1","other_tags":"\"building\"=>\"yes\",\"height\"=>\"12.5\""},"geometry":{"type":"MultiPolygon","coordinates":[[[[5.5,47.2],[5.501,47.2],[5.501,47.201],[5.5,47.2]]]]}},
        {"type":"Feature","properties":{"highway":"primary","lanes":"4"},"geometry":{"type":"LineString","coordinates":[[5.5,47.2],[5.51,47.2]]}}]})");
    REQUIRE(tagged);
    REQUIRE(tagged->size() == 2);
    CHECK((*tagged)[0].height == 12.5);
    CHECK((*tagged)[1].width == Approx(13.6));
    const auto bare = read_geojson(R"({"features":[{"properties":{"HEIGHT":9,"id":3},"geometry":{"type":"Polygon","coordinates":[[[500000,5200000],[500020,5200000],[500020,5200010],[500000,5200000]]]}}],"crs":{"properties":{"name":"urn:ogc:def:crs:EPSG::32631"}}})");
    REQUIRE(bare);
    CHECK((*bare)[0].kind == PlaceKind::building);
    CHECK((*bare)[0].height == 9);
    CHECK((*bare)[0].lines[0][0].lon == Approx(3.0));
    CHECK_FALSE(read_geojson("{}"));
    CHECK_FALSE(read_geojson(std::string(100000, '[')));
    CHECK_FALSE(read_geojson(R"({"features":[],"crs":{"properties":{"name":"EPSG:27700"}}})"));
    CHECK_FALSE(read_overpass("<html>busy</html>"));
    // Damaged answers never crash, and neither does a map made of them.
    std::mt19937 engine(7);
    const std::string good = town_json({5.5, 47.25});
    for (int i = 0; i < 150; ++i) {
        std::string bad = good;
        for (int k = 0; k < 12; ++k) { const std::size_t at = engine() % bad.size(); if (bad[at] >= '0' && bad[at] <= '9') bad[at] = static_cast<char>('0' + engine() % 10); else if (k == 0 && i % 5 == 0) bad[at] = static_cast<char>(engine()); }
        PlaceData d;
        d.middle = {5.5, 47.25};
        if (auto things = read_overpass(bad)) d.things = std::move(*things);
        MapDocument map;
        MapEdit e(map, "Bad");
        static_cast<void>(make_place(map, e, d, usual()));
        e.commit();
        static_cast<void>(check_map(map.content()));
    }
    CHECK(read_place_names(R"([{"display_name":"Carentan","lat":"49.3","lon":"-1.24"},{"x":1}])")->size() == 1);
    CHECK(overpass_question({5.5, 47.25}, 300).find("[bbox:47.2") != std::string::npos);
}

TEST_CASE("A dense town stays inside of the limits of the game", "[place][make]") {
    PlaceSpec s = usual();
    s.width = s.depth = 500, s.most = 2000;
    const PlaceData data = city();
    const auto begin = std::chrono::steady_clock::now();
    const Made made(data, s);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    std::printf("%zu buildings, %zu left out, %zu brushes in %.0f ms\n", made.result.buildings, made.result.left_out, made.result.brushes, seconds * 1000);
    CHECK(made.result.buildings > 700);
    CHECK(made.result.brushes < max_place_brushes + 200);
    CHECK(made.result.buildings + made.result.left_out <= 900);
}

TEST_CASE("The square picture of the Earth, and back", "[place][world]") {
    CHECK(to_world({-180, web_map_edge}).x == 0);
    CHECK(std::abs(to_world({0, web_map_edge}).y) < 1e-9);
    CHECK(std::abs(to_world({0, 0}).y - 0.5) < 1e-12);
    for (const GeoPoint p : {GeoPoint{-1.2437, 49.3056}, GeoPoint{151.2, -33.86}, GeoPoint{-179.9, 70}}) {
        const GeoPoint q = from_world(to_world(p));
        CHECK(std::abs(p.lon - q.lon) < 1e-9);
        CHECK(std::abs(p.lat - q.lat) < 1e-9);
    }
    // The tile that OpenStreetMap has for the center of Carentan, see tiles_around.
    const GeoXY w = to_world({-1.2437, 49.3056});
    const TileSpan t = tiles_around({-1.2437, 49.3056}, 1);
    CHECK(static_cast<int>(w.x * std::exp2(t.zoom)) == t.x0);
    CHECK(static_cast<int>(w.y * std::exp2(t.zoom)) == t.y0);
}

TEST_CASE("Pictures of the World tab: kept, damaged, missing and outside of the Earth", "[place][world]") {
    const TempDir dir;
    PlaceFetch f;
    f.cache = dir.path();
    f.servers = {"test", "", "", "https://h/{z}/{x}/{y}", "https://s/{z}/{x}/{y}", ""};
    int asked = 0;
    f.get = [&](const std::vector<WebRequest>& requests, const std::string&, const std::function<bool()>&) -> Status {
        for (const WebRequest& r : requests) {
            ++asked;
            Image image{256, 256, std::vector<std::uint8_t>(256 * 256 * 4, 128), false};
            if (r.url.ends_with("/1")) image.width = 128; // the wrong size
            if (r.url.ends_with("/2")) static_cast<void>(save_file(r.file, "<html>"));
            else if (!r.url.ends_with("/3")) static_cast<void>(save_file(r.file, encode_png(image)));
        }
        return Error{ErrorCode::io, "some are missing.", "", ""};
    };
    const auto get = [&](std::vector<WorldTile> tiles, Status* status = nullptr) {
        std::vector<bool> there;
        const Status s = get_world_tiles(f, tiles, [&](const WorldTile&, std::optional<Image> image) { there.push_back(image.has_value()); }, {});
        if (status) *status = s;
        return there;
    };
    using L = WorldLayer;
    Status status;
    CHECK(get({{L::streets, 3, 0, 0}, {L::streets, 3, 0, 1}, {L::streets, 3, 0, 2}, {L::streets, 3, 0, 3}, {L::hills, 3, 0, 4}}, &status) == std::vector{true, false, false, false, true});
    CHECK(status);
    CHECK(asked == 5);
    CHECK(get({{L::streets, 3, 0, 0}, {L::hills, 3, 0, 4}}) == std::vector{true, true});
    CHECK(asked == 5); // from the disk
    CHECK(get({{L::streets, 3, 8, 0}, {L::streets, 3, -1, 0}, {L::streets, 25, 0, 0}, {L::satellite, 3, 0, 0}}) == std::vector(4, false));
    CHECK(asked == 5); // nothing outside of the Earth, and no server for the satellite
    CHECK(get({{L::streets, 3, 1, 3}}, &status) == std::vector{false});
    CHECK_FALSE(status);
    forget_old_tiles(f.cache);
    CHECK(get({{L::streets, 3, 0, 0}}) == std::vector{true});
    CHECK(asked == 6);
    // Level ground has no shade, a slope has.
    Image flat{256, 256, std::vector<std::uint8_t>(256 * 256 * 4, 128), false};
    CHECK(shade_heights(flat, 12, 1400).rgba[4 * 1000 + 3] == 0);
    for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) flat.rgba[static_cast<std::size_t>(y * 256 + x) * 4 + 1] = static_cast<std::uint8_t>(x);
    CHECK(shade_heights(flat, 12, 1400).rgba[4 * 1000 + 3] > 0);
}

TEST_CASE("The places to begin at are on the Earth", "[place][world]") {
    const auto servers = read_place_servers(path_from_utf8(SPLINE_DATA));
    REQUIRE(servers);
    CHECK_FALSE(servers->streets.empty());
    const auto text = read_file(path_from_utf8(SPLINE_DATA) / "world_places.json", 1u << 20);
    REQUIRE(text);
    const auto root = nlohmann::json::parse(*text);
    std::set<std::string> names;
    for (const auto& p : root["places"]) {
        CHECK(names.insert(p[0]).second);
        CHECK(std::abs(p[1].get<double>()) < 70);
        CHECK(std::abs(p[2].get<double>()) < 180);
    }
    CHECK(names.size() > 50);
}

// ---- Bridges
namespace {

struct Drawn { std::string tags; std::vector<GeoXY> line; };
PlaceData river_place(const std::vector<Drawn>& ways, double bank = 0) {
    PlaceData d;
    d.middle = {5.5, 47.25}, d.radius = 400;
    const LocalFrame frame(d.middle);
    std::string out = "{\"elements\":[";
    for (const Drawn& w : ways) {
        out += std::string(&w == ways.data() ? "" : ",") + "{\"type\":\"way\",\"id\":1,\"tags\":{" + w.tags + "},\"geometry\":[";
        for (std::size_t i = 0; i < w.line.size(); ++i) {
            const GeoPoint p = frame.to_degrees(w.line[i]);
            char text[80];
            std::snprintf(text, sizeof text, "%s{\"lat\":%.8f,\"lon\":%.8f}", i ? "," : "", p.lat, p.lon);
            out += text;
        }
        out += "]}";
    }
    auto things = read_overpass(out + "]}");
    REQUIRE(things);
    d.things = std::move(*things);
    d.heights = town_heights(d.middle);
    // A river bed between two banks that are not equally high, from the west to the east.
    for (int y = 0; y < d.heights.height; ++y) for (int x = 0; x < d.heights.width; ++x) {
        const double north = 500 - (y + 0.5) * 5;
        d.heights.values[static_cast<std::size_t>(y * d.heights.width + x)] = static_cast<float>(std::abs(north) < 62 ? 250 : north > 0 ? 256 + bank : 256);
    }
    return d;
}
const std::string of_bridge = "\"bridge\":\"yes\",\"layer\":\"1\",";
// The way Linz has it: lanes, tracks and paths, each a line, some in two pieces that meet above the water.
std::vector<Drawn> like_linz() {
    const std::string lane = "\"highway\":\"primary\",\"oneway\":\"yes\",", tram = "\"railway\":\"tram\"", path = "\"highway\":\"path\"";
    return {{"\"natural\":\"water\"", {{-450, -62}, {450, -62}, {450, 62}, {-450, 62}, {-450, -62}}}, {"\"waterway\":\"river\"", {{-450, 5}, {0, -3}, {450, 4}}},
            {of_bridge + lane + "\"lanes\":\"3\"", {{-6, 80}, {-6, 10}}}, {of_bridge + lane + "\"lanes\":\"3\"", {{-6, 10}, {-6.4, -80}}}, {of_bridge + tram, {{-1.6, 80}, {-1.6, -80}}}, {of_bridge + tram, {{1.6, -80}, {1.5, 0}}}, {of_bridge + tram, {{1.5, 0}, {1.6, 80}}},
            {of_bridge + lane + "\"lanes\":\"2\"", {{6, -80}, {6, -40}}}, {of_bridge + lane + "\"lanes\":\"2\"", {{6, -40}, {6, 80}}}, {of_bridge + path, {{-12, 80}, {-12, -80}}}, {of_bridge + path, {{12, -78}, {12, 82}}},
            {lane + "\"lanes\":\"2\"", {{6, -190}, {6, -80}}}, {lane + "\"lanes\":\"3\"", {{-6, 190}, {-6, 80}}}, {lane + "\"lanes\":\"3\"", {{-6.4, -80}, {-6, -190}}}, {lane + "\"lanes\":\"2\"", {{6, 80}, {6, 190}}}};
}
struct Bridges {
    Made made;
    GroundHeight ground;
    PlaceFrame frame;
    LocalFrame local;
    std::vector<const Brush*> parts;
    std::vector<std::string> names;
    double water = -1e18;
    Bridges(const PlaceData& data, const PlaceSpec& s) : made(data, s), ground(made.map.content()), frame(data, s), local(data.middle) {
        for (const Entity& e : made.map.content().entities) {
            const std::string* n = e.find("_bridge");
            if (n) names.push_back(*n);
            for (const PrimitivePtr& p : e.primitives) if (const Brush* b = p->brush()) {
                INFO((n ? *n : ""));
                CHECK(build_shape(*b).problem == BrushProblem::none);
                if (n) parts.push_back(b);
                else if (&e == made.map.content().entities.data() && made.map.content().shaders.name(b->faces[0].shader) == "t/water") water = std::max(water, bounds_of(*p).max.z);
            }
        }
        CHECK(made.result.bridges == names.size());
    }
    Flat at(double x, double y) const { return frame.to_map(local.to_degrees({x, y})); }
    // The highest top of a bridge here, or NaN
    double top(Flat p) const {
        double best = NAN;
        for (const Brush* b : parts) {
            double low = -1e18, high = 1e18;
            for (const Face& f : b->faces) {
                const Plane plane = f.plane();
                const double rest = plane.dist - plane.normal.x * p.x - plane.normal.y * p.y;
                if (std::abs(plane.normal.z) < 1e-9) { if (rest < -0.01) low = 1e18; }
                else if (plane.normal.z > 0) high = std::min(high, rest / plane.normal.z);
                else low = std::max(low, rest / plane.normal.z);
            }
            if (low < high) best = std::fmax(best, high);
        }
        return best;
    }
    // From one point to another on foot: no step is higher than the 18 units a player can climb (STEPSIZE in bg_local.h).
    void walk(GeoXY a, GeoXY b, double least = -1e18) const {
        double before = NAN;
        const Flat p = at(a.x, a.y), q = at(b.x, b.y);
        const int n = static_cast<int>(std::hypot(q.x - p.x, q.y - p.y) / 12);
        for (int i = 0; i <= n; ++i) {
            const double t = double(i) / n;
            const Flat m{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t};
            const double here = std::fmax(top(m), ground.at(m.x, m.y).value_or(-1e18));
            INFO("at " << a.x + (b.x - a.x) * t << " " << a.y + (b.y - a.y) * t << ": " << here << " after " << before << ", ground " << ground.at(m.x, m.y).value_or(-1e18) << ", bridge " << top(m));
            REQUIRE(here > least);
            if (std::isfinite(before)) REQUIRE(std::abs(here - before) <= 18);
            before = here;
        }
    }
};

} // namespace

TEST_CASE("A bridge that is drawn in many pieces is one bridge above the water", "[place][make][bridge]") {
    for (const double bank : {0.0, 3.0}) for (const double turn : {0.0, 27.0}) for (const double scale : {39.37, 20.0}) {
        INFO(bank << " " << turn << " " << scale);
        PlaceSpec s = usual();
        s.width = s.depth = 360, s.turn = turn, s.scale = scale;
        const Bridges b(river_place(like_linz(), bank), s);
        REQUIRE(b.names.size() == 1);
        CHECK(b.water > -1e17);
        for (const double x : {-12.0, -6.0, 0.0, 6.0, 12.0}) b.walk({x, -78}, {x, 78}, b.water + 8);
        for (const double x : {-6.0, 6.0}) b.walk({x, -130}, {x, 130}, b.water); // from the street onto it, and off again
        for (double y = -70; y <= 70; y += 10) b.walk({-12.3, y}, {12.3, y}, b.water + 8);                     // no gaps between the lanes
    }
}

TEST_CASE("Bridges with bends, ramps, streets below and ends outside of the map", "[place][make][bridge]") {
    PlaceSpec s = usual();
    s.width = s.depth = 360;
    const std::vector<Drawn> all = like_linz();
    const std::vector<Drawn> river(all.begin(), all.begin() + 2);
    const auto with = [&](std::vector<Drawn> more) { std::vector<Drawn> out = river; out.insert(out.end(), more.begin(), more.end()); return river_place(out); };
    {
        INFO("a bend");
        const Bridges b(with({{of_bridge + "\"highway\":\"secondary\"", {{-40, -80}, {-30, -30}, {-5, 15}, {40, 50}, {70, 66}}}}), s);
        REQUIRE(b.names.size() == 1);
        b.walk({-40, -80}, {-30, -30}, b.water), b.walk({-30, -30}, {-5, 15}, b.water), b.walk({-5, 15}, {40, 50}, b.water), b.walk({40, 50}, {70, 66}, b.water);
    }
    {
        INFO("a street below, and a path that joins from the side");
        const Bridges b(with({{of_bridge + "\"highway\":\"primary\",\"lanes\":\"4\"", {{0, -110}, {0, 110}}}, {"\"highway\":\"residential\"", {{-170, 80}, {170, 80}}}, {of_bridge + "\"highway\":\"footway\"", {{0, 20}, {50, 20}, {50, 90}}}}), s);
        REQUIRE(b.names.size() == 2);
        b.walk({0, -110}, {0, 110}, b.water);
        b.walk({2, 20}, {50, 20}, b.water), b.walk({50, 20}, {50, 90}, b.water);
    }
    {
        INFO("a ramp that turns back on itself, as in Linz");
        const Bridges b(with({{of_bridge + "\"highway\":\"cycleway\",\"width\":\"3.5\"", {{38, 90}, {7, 73}, {-14, 72}, {-16, 75}, {-13, 78}, {2, 86}}}}), s);
        REQUIRE(b.names.size() == 1);
        b.walk({38, 90}, {7, 73}), b.walk({7, 73}, {-14, 72}), b.walk({-14, 72}, {-16, 75}), b.walk({-16, 75}, {-13, 78});
    }
    {
        INFO("two bridges beside each other stay two");
        const Bridges b(with({{of_bridge + "\"highway\":\"primary\"", {{-40, -80}, {-40, 80}}}, {of_bridge + "\"highway\":\"primary\"", {{40, -80}, {40, 80}}}}), s);
        CHECK(b.names.size() == 2);
    }
    {
        INFO("longer than the map");
        s.width = s.depth = 80;
        const Bridges b(with({{of_bridge + "\"highway\":\"primary\"", {{0, -300}, {0, 300}}}}), s);
        REQUIRE(b.names.size() == 1);
        b.walk({0, -38}, {0, 38}, b.water);
        for (const Entity& e : b.made.map.content().entities) if (e.find("_bridge")) { const Aabb box = box_of(e); CHECK(std::max(box.max.y, -box.min.y) <= 41 * s.scale + 200); }
        s.width = s.depth = 360;
    }
    // Odd ones: any lines at all give valid blocks, or nothing.
    std::mt19937 engine(11);
    const auto any = [&](double most) { return (engine() / 4294967295.0 * 2 - 1) * most; };
    for (int i = 0; i < 60; ++i) {
        std::vector<Drawn> odd;
        for (int k = 0; k < 6; ++k) {
            Drawn d{of_bridge + (k % 3 ? "\"highway\":\"primary\"" : k % 2 ? "\"railway\":\"rail\"" : "\"highway\":\"footway\""), {}};
            GeoXY p{any(150), any(150)};
            for (int n = 0; n < 2 + k; ++n) d.line.push_back(p), p.x += any(i % 3 ? 40 : 3), p.y += any(i % 3 ? 40 : 3);
            if (k % 2) d.line.front() = odd.back().line.back();
            odd.push_back(d);
        }
        INFO(i);
        const Bridges b(with(odd), s);
        CHECK(b.names.size() <= 6);
    }
}

// With an answer of OpenStreetMap and its heights in a folder, see docs/adr/0017-real-places.md. Says how one walks over all bridges.
TEST_CASE("Bridges of a real place", "[.][realbridges]") {
    const char *folder = std::getenv("SPLINE_ANSWERS"), *where = std::getenv("SPLINE_AT");
    if (!folder || !where) SKIP("SPLINE_ANSWERS and SPLINE_AT are not set.");
    PlaceData d;
    REQUIRE(std::sscanf(where, "%lf %lf", &d.middle.lon, &d.middle.lat) == 2);
    const auto text = read_file(path_from_utf8(folder) / "map.json", 64u << 20);
    REQUIRE(text);
    auto things = read_overpass(*text);
    REQUIRE(things);
    d.things = std::move(*things), d.radius = 300;
    d.heights = town_heights(d.middle);
    for (float& h : d.heights.values) h = 255 + (h - 30) * 0.1f;
    PlaceSpec s = usual();
    s.width = s.depth = 380;
    const Bridges b(d, s);
    for (const std::string& n : b.names) std::printf("%s\n", n.c_str());
    const Aabb all = box_of(b.made.map.content().entities[0]);
    for (const PlaceThing& t : d.things) {
        if (!t.bridge || t.area || t.tunnel) continue;
        double before = NAN, worst = 0, low = 1e18;
        Flat bad{};
        for (std::size_t i = 0; i + 1 < t.lines[0].size(); ++i) {
            const Flat p = b.frame.to_map(t.lines[0][i]), q = b.frame.to_map(t.lines[0][i + 1]);
            const int n = std::max(1, static_cast<int>(std::hypot(q.x - p.x, q.y - p.y) / 12));
            for (int k = 0; k <= n; ++k) {
                const Flat m{p.x + (q.x - p.x) * k / n, p.y + (q.y - p.y) * k / n};
                if (std::max(std::abs(m.x), std::abs(m.y)) > 190 * s.scale || m.x < all.min.x) continue;
                const double here = std::fmax(b.top(m), b.ground.at(m.x, m.y).value_or(-1e18));
                if (std::isfinite(before) && std::abs(here - before) > worst) worst = std::abs(here - before), bad = m;
                before = here, low = std::min(low, here - b.water);
            }
        }
        std::printf("%-26s width %4.1f points %2zu: highest step %6.1f at %.0f %.0f, %.0f above the water\n", t.name.empty() ? t.kind == PlaceKind::rail ? "rail" : t.foot ? "path" : "road" : t.name.c_str(), t.width, t.lines[0].size(), worst, bad.x, bad.y, low);
    }
}
