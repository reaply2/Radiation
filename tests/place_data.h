#pragma once
// A little town that we made up, as OpenStreetMap would answer.
#include "build/place_fetch.h"
#include "core/file_io.h"
#include "map/place.h"
#include "map/polygon.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace spline {

inline std::string town_json(GeoPoint middle, double turn = 0) {
    const LocalFrame frame(middle);
    std::string out = "{\"elements\":[";
    bool first = true;
    const auto geometry = [&](const std::vector<GeoXY>& line) {
        std::string s = "[";
        for (const GeoXY m : line) {
            const double c = std::cos(turn), n = std::sin(turn);
            const GeoPoint p = frame.to_degrees({m.x * c - m.y * n, m.x * n + m.y * c});
            char text[80];
            std::snprintf(text, sizeof text, "%s{\"lat\":%.8f,\"lon\":%.8f}", s.size() > 1 ? "," : "", p.lat, p.lon);
            s += text;
        }
        return s + "]";
    };
    const auto way = [&](const std::string& tags, const std::vector<GeoXY>& line) {
        out += std::string(first ? "" : ",") + "{\"type\":\"way\",\"id\":1,\"tags\":{" + tags + "},\"geometry\":" + geometry(line) + "}";
        first = false;
    };
    const auto box = [](double x, double y, double w, double d) { return std::vector<GeoXY>{{x, y}, {x + w, y}, {x + w, y + d}, {x, y + d}, {x, y}}; };
    way("\"building\":\"house\",\"building:levels\":\"2\",\"roof:shape\":\"gabled\",\"name\":\"Old \\\"Mill\\\"\"", box(10, 10, 12, 8));
    way("\"building\":\"yes\"", box(-30, 12, 9, 14));
    way("\"building\":\"yes\"", box(-21, 12, 10, 14)); // against the one before
    way("\"building\":\"church\",\"height\":\"25 m\",\"name\":\"Church\"", {{40, 20}, {60, 20}, {60, 30}, {80, 30}, {80, 45}, {60, 45}, {60, 55}, {40, 55}, {40, 20}});
    way("\"building\":\"garage\"", box(30, 10, 4, 6));
    way("\"building\":\"apartments\",\"building:levels\":\"5\",\"roof:shape\":\"hipped\"", box(-60, -40, 30, 12));
    way("\"highway\":\"residential\",\"name\":\"Main Street\"", {{-200, 0}, {0, 0}, {200, 6}});
    way("\"highway\":\"tertiary\",\"bridge\":\"yes\"", {{100, -20}, {100, -70}});
    way("\"highway\":\"tertiary\"", {{100, 3}, {100, -20}});
    way("\"highway\":\"footway\"", {{0, 0}, {-10, 60}, {-40, 90}});
    way("\"waterway\":\"river\",\"width\":\"16\"", {{-200, -60}, {0, -50}, {200, -45}});
    way("\"natural\":\"water\"", box(-90, 60, 35, 25));
    way("\"landuse\":\"forest\"", box(20, 70, 80, 50));
    way("\"landuse\":\"farmland\"", box(-140, 20, 45, 70));
    way("\"amenity\":\"parking\"", box(-10, -30, 25, 18));
    way("\"barrier\":\"wall\",\"height\":\"2\"", {{8, 5}, {30, 5.5}});
    way("\"barrier\":\"hedge\"", {{36, 60}, {80, 60}});
    way("\"natural\":\"tree_row\"", {{-120, 6}, {-40, 6}});
    // A house around a yard, whose outline comes in two pieces.
    out += ",{\"type\":\"relation\",\"tags\":{\"type\":\"multipolygon\",\"building\":\"yes\",\"height\":\"12\"},\"members\":[{\"type\":\"way\",\"role\":\"outer\",\"geometry\":" + geometry({{-80, 10}, {-50, 10}, {-50, 40}}) + "},{\"type\":\"way\",\"role\":\"outer\",\"geometry\":" + geometry({{-80, 10}, {-80, 40}, {-50, 40}}) + "},{\"type\":\"way\",\"role\":\"inner\",\"geometry\":" + geometry(box(-72, 18, 14, 14)) + "}]}";
    const GeoPoint tree = frame.to_degrees({0, 12});
    char text[120];
    std::snprintf(text, sizeof text, ",{\"type\":\"node\",\"lat\":%.8f,\"lon\":%.8f,\"tags\":{\"natural\":\"tree\"}}", tree.lat, tree.lon);
    return out + text + "]}";
}

inline double town_height(GeoXY m) { return 30 + m.x * 0.03 + 5 * std::sin(m.x / 45) + 3 * std::cos(m.y / 60); }
inline Raster town_heights(GeoPoint middle, double reach = 500, double step_metres = 5) {
    const LocalFrame frame(middle);
    Raster r;
    r.epsg = 4326, r.width = r.height = static_cast<int>(2 * reach / step_metres);
    const GeoPoint corner = frame.to_degrees({-reach, reach}), next = frame.to_degrees({-reach + step_metres, reach - step_metres});
    r.left = corner.lon, r.top = corner.lat, r.step_x = next.lon - corner.lon, r.step_y = corner.lat - next.lat;
    for (int y = 0; y < r.height; ++y) for (int x = 0; x < r.width; ++x) r.values.push_back(static_cast<float>(town_height({-reach + (x + 0.5) * step_metres, reach - (y + 0.5) * step_metres})));
    return r;
}
inline PlaceData town(double turn = 0) {
    PlaceData d;
    d.middle = {5.5, 47.25}, d.radius = 300, d.name = "Little town", d.from_osm = true;
    if (auto things = read_overpass(town_json(d.middle, turn))) d.things = std::move(*things);
    d.heights = town_heights(d.middle);
    return d;
}

// A dense old town of 900 houses, for the speed.
inline PlaceData city() {
    PlaceData d;
    d.middle = {5.5, 47.25}, d.radius = 500, d.from_osm = true;
    const LocalFrame frame(d.middle);
    const auto add = [&](PlaceKind kind, std::vector<GeoXY> line, bool area, double levels) {
        PlaceThing t;
        t.kind = kind, t.area = area, t.levels = levels, t.house = area, t.width = 6;
        t.lines.emplace_back();
        for (const GeoXY m : line) t.lines[0].push_back(frame.to_degrees({m.x * 0.98 - m.y * 0.2, m.x * 0.2 + m.y * 0.98}));
        d.things.push_back(std::move(t));
    };
    for (int i = 0; i < 30; ++i) for (int j = 0; j < 30; ++j) {
        const double x = -240 + i * 16 + (i / 5) * 3, y = -240 + j * 16 + (j % 2) * 3, w = 11 + (i * 7 + j * 3) % 5, h = 9 + (i * 5 + j) % 5;
        if ((i + j) % 4 == 0) add(PlaceKind::building, {{x, y}, {x + w, y}, {x + w, y + h}, {x + w / 2, y + h}, {x + w / 2, y + h * 0.6}, {x, y + h * 0.6}}, true, 1 + (i + j) % 5);
        else add(PlaceKind::building, {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}}, true, 1 + (i * j) % 4);
    }
    for (int i = 0; i < 16; ++i) add(PlaceKind::road, {{-250, -244.0 + i * 32}, {250, -244.0 + i * 32}}, false, 0), add(PlaceKind::road, {{-243.0 + i * 32, -250}, {-243.0 + i * 32, 250}}, false, 0);
    d.heights = town_heights(d.middle);
    return d;
}


// A picture for the World tab, painted from what is above, so that nothing has to come from a server.
inline Image painted_tile(const PlaceData& data, int zoom, int x, int y) {
    Image out{256, 256, std::vector<std::uint8_t>(256 * 256 * 4, 255), false};
    const auto dot = [&](int px, int py, int r, int g, int b) {
        std::uint8_t* c = &out.rgba[static_cast<std::size_t>(py * 256 + px) * 4];
        c[0] = static_cast<std::uint8_t>(r), c[1] = static_cast<std::uint8_t>(g), c[2] = static_cast<std::uint8_t>(b);
    };
    for (int py = 0; py < 256; ++py) for (int px = 0; px < 256; ++px) dot(px, py, 226, 236, 214);
    const auto at = [&](GeoPoint p) { const GeoXY w = to_world(p); return Flat{(w.x * std::exp2(zoom) - x) * 256, (w.y * std::exp2(zoom) - y) * 256}; };
    const double metre = 256 * std::exp2(zoom) / metres_across(data.middle.lat);
    for (int pass = 0; pass < 3; ++pass) for (const PlaceThing& t : data.things) {
        const bool house = t.kind == PlaceKind::building, water = t.kind == PlaceKind::water || t.kind == PlaceKind::stream, road = t.kind == PlaceKind::road;
        if (t.lines.empty() || pass != (house ? 2 : road ? 1 : 0)) continue;
        Ring r;
        for (const GeoPoint p : t.lines[0]) r.push_back(at(p));
        const double wide = std::max(t.width, 3.0) * metre / 2;
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        for (const Flat p : r) x0 = std::min(x0, p.x - wide), y0 = std::min(y0, p.y - wide), x1 = std::max(x1, p.x + wide), y1 = std::max(y1, p.y + wide);
        for (int py = std::max(0, static_cast<int>(y0)); py < std::min(256.0, y1); ++py) for (int px = std::max(0, static_cast<int>(x0)); px < std::min(256.0, x1); ++px) {
            const Flat p{px + 0.5, py + 0.5};
            bool in = t.area && contains(r, p);
            if (!t.area) for (std::size_t i = 0; i + 1 < r.size() && !in; ++i) {
                const Flat d{r[i + 1].x - r[i].x, r[i + 1].y - r[i].y};
                const double k = std::clamp(((p.x - r[i].x) * d.x + (p.y - r[i].y) * d.y) / std::max(d.x * d.x + d.y * d.y, 1e-9), 0.0, 1.0);
                in = std::hypot(p.x - r[i].x - d.x * k, p.y - r[i].y - d.y * k) < wide;
            }
            if (in) house ? dot(px, py, 205, 180, 160) : water ? dot(px, py, 150, 200, 225) : road ? dot(px, py, 255, 255, 255) : dot(px, py, 190, 220, 170);
        }
    }
    return out;
}
// In place of the internet.
inline WebGet painted_web(PlaceData data) {
    return [data = std::move(data)](const std::vector<WebRequest>& requests, const std::string&, const std::function<bool()>&) -> Status {
        for (const WebRequest& r : requests) {
            int z = 0, x = 0, y = 0;
            const auto tile = r.url.find("openstreetmap.org/");
            if (tile == std::string::npos || r.url.find("search") != std::string::npos || std::sscanf(r.url.c_str() + tile + 18, "%d/%d/%d", &z, &x, &y) != 3) continue;
            if (auto s = save_file(r.file, encode_png(painted_tile(data, z, x, y))); !s) return s.error();
        }
        return {};
    };
}

} // namespace spline
