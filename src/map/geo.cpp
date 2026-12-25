#include "map/geo.h"

#include "core/platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <functional>
#include <numbers>

namespace spline {
namespace {

using Json = nlohmann::json;
constexpr double rad = std::numbers::pi / 180, earth = 6378137.0, flat = 1 / 298.257223563;
constexpr double web_edge = earth * std::numbers::pi;

struct Zone { int zone = 0; bool south = false; };
Zone utm(int epsg) {
    if (epsg >= 32601 && epsg <= 32660) return {epsg - 32600, false};
    if (epsg >= 32701 && epsg <= 32760) return {epsg - 32700, true};
    if (epsg >= 25828 && epsg <= 25838) return {epsg - 25800, false};
    if (epsg >= 26901 && epsg <= 26923) return {epsg - 26900, false};
    return {};
}

// The transverse Mercator projection after Krueger, good to less than a millimetre inside of a zone.
constexpr double n1 = flat / (2 - flat), n2 = n1 * n1, n3 = n2 * n1;
constexpr double meridian = earth / (1 + n1) * (1 + n2 / 4 + n2 * n2 / 64);
constexpr std::array<double, 3> forth{n1 / 2 - 2 * n2 / 3 + 5 * n3 / 16, 13 * n2 / 48 - 3 * n3 / 5, 61 * n3 / 240};
constexpr std::array<double, 3> back{n1 / 2 - 2 * n2 / 3 + 37 * n3 / 96, n2 / 48 + n3 / 15, 17 * n3 / 480};
constexpr std::array<double, 3> angle{2 * n1 - 2 * n2 / 3 - 2 * n3, 7 * n2 / 3 - 8 * n3 / 5, 56 * n3 / 15};

GeoXY to_utm(GeoPoint p, Zone z) {
    const double lat = p.lat * rad, lon = (p.lon - (z.zone * 6 - 183)) * rad, e = 2 * std::sqrt(n1) / (1 + n1);
    const double t = std::sinh(std::atanh(std::sin(lat)) - e * std::atanh(e * std::sin(lat)));
    const double xi = std::atan2(t, std::cos(lon)), eta = std::atanh(std::sin(lon) / std::sqrt(1 + t * t));
    double x = eta, y = xi;
    for (int i = 0; i < 3; ++i) {
        const double k = 2.0 * (i + 1);
        x += forth[static_cast<std::size_t>(i)] * std::cos(k * xi) * std::sinh(k * eta), y += forth[static_cast<std::size_t>(i)] * std::sin(k * xi) * std::cosh(k * eta);
    }
    return {500000 + 0.9996 * meridian * x, (z.south ? 10000000 : 0) + 0.9996 * meridian * y};
}
GeoPoint from_utm(GeoXY p, Zone z) {
    const double y = (p.y - (z.south ? 10000000 : 0)) / (0.9996 * meridian), x = (p.x - 500000) / (0.9996 * meridian);
    double xi = y, eta = x;
    for (int i = 0; i < 3; ++i) {
        const double k = 2.0 * (i + 1);
        xi -= back[static_cast<std::size_t>(i)] * std::sin(k * y) * std::cosh(k * x), eta -= back[static_cast<std::size_t>(i)] * std::cos(k * y) * std::sinh(k * x);
    }
    const double c = std::asin(std::clamp(std::sin(xi) / std::cosh(eta), -1.0, 1.0));
    double lat = c;
    for (int i = 0; i < 3; ++i) lat += angle[static_cast<std::size_t>(i)] * std::sin(2.0 * (i + 1) * c);
    return {z.zone * 6 - 183 + std::atan2(std::sinh(eta), std::cos(xi)) / rad, lat / rad};
}

// ---- Tags
using Tags = std::function<std::string(const char*)>; // an empty string when it is not there

double metres(std::string_view text) { // "12", "12.5 m", "40 ft", "40'"
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    double v = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), v);
    if (error != std::errc() || !std::isfinite(v)) return 0;
    std::string_view unit(end, static_cast<std::size_t>(text.data() + text.size() - end));
    while (!unit.empty() && unit.front() == ' ') unit.remove_prefix(1);
    if (unit.starts_with("ft") || unit.starts_with("'")) v *= 0.3048;
    return v;
}
bool one_of(std::string_view v, std::initializer_list<std::string_view> list) { return std::find(list.begin(), list.end(), v) != list.end(); }

std::optional<PlaceThing> thing_of(const Tags& tag, bool closed, bool point) {
    PlaceThing t;
    t.name = tag("name").substr(0, 80);
    const std::string building = tag("building"), part = tag("building:part"), highway = tag("highway"), railway = tag("railway"), waterway = tag("waterway"), natural = tag("natural"), land = tag("landuse"), leisure = tag("leisure"), barrier = tag("barrier"), area = tag("area"), amenity = tag("amenity"), man = tag("man_made");
    const auto yes = [](const std::string& v) { return !v.empty() && v != "no"; };
    if (yes(tag("location")) && tag("location") == "underground") return std::nullopt;
    t.layer = static_cast<int>(std::clamp(metres(tag("layer")), -9.0, 9.0));
    t.bridge = yes(tag("bridge")), t.tunnel = yes(tag("tunnel")) && tag("tunnel") != "building_passage";
    if (point) {
        if (natural != "tree") return std::nullopt;
        t.kind = PlaceKind::tree, t.height = std::clamp(metres(tag("height")), 0.0, 60.0);
        return t;
    }
    if (closed && (yes(building) || yes(part))) {
        t.kind = yes(part) && !yes(building) ? PlaceKind::building_part : PlaceKind::building, t.area = true;
        const std::string& use = yes(building) ? building : part;
        t.height = std::clamp(metres(tag("height")), 0.0, 900.0), t.min_height = std::clamp(metres(tag("min_height")), 0.0, 900.0);
        t.levels = std::clamp(metres(tag("building:levels")), 0.0, 200.0), t.min_level = std::clamp(metres(tag("building:min_level")), 0.0, 200.0);
        t.roof_levels = std::clamp(metres(tag("roof:levels")), 0.0, 20.0), t.roof_height = std::clamp(metres(tag("roof:height")), 0.0, 200.0);
        t.roof = tag("roof:shape");
        t.small = one_of(use, {"garage", "garages", "shed", "hut", "carport", "roof", "kiosk", "greenhouse", "service", "cabin", "toilets", "bunker"});
        t.tall = one_of(use, {"church", "cathedral", "chapel", "tower", "castle"});
        t.open_sides = use == "roof" || use == "carport" || tag("wall") == "no";
        t.house = one_of(use, {"yes", "house", "detached", "residential", "terrace", "semidetached_house", "farm", "bungalow", "barn", "farm_auxiliary", "church", "chapel", "cathedral", "stable"});
        return t;
    }
    if (!highway.empty()) {
        if (one_of(highway, {"proposed", "construction", "corridor", "elevator", "razed", "abandoned", "platform", "raceway", "bus_stop"})) return std::nullopt;
        if (closed && (area == "yes")) { t.kind = PlaceKind::paved, t.area = true; return t; }
        t.kind = PlaceKind::road;
        t.foot = one_of(highway, {"footway", "path", "steps", "cycleway", "bridleway", "track"});
        t.width = std::clamp(metres(tag("width")), 0.0, 60.0);
        const double lanes = std::clamp(metres(tag("lanes")), 0.0, 12.0);
        if (t.width <= 0) t.width = lanes > 0 && !t.foot ? lanes * 3.2 + 0.8 : one_of(highway, {"motorway", "trunk"}) ? 11 : one_of(highway, {"primary", "secondary"}) ? 8 : highway == "tertiary" ? 7 : one_of(highway, {"footway", "path", "steps", "bridleway"}) ? 1.8 : one_of(highway, {"cycleway", "track"}) ? 2.6 : highway == "service" ? 3.6 : highway == "pedestrian" ? 6 : 5.5;
        return t;
    }
    if (one_of(railway, {"rail", "light_rail", "tram", "narrow_gauge", "disused", "preserved"})) { t.kind = PlaceKind::rail, t.width = 3.2; return t; }
    if (natural == "coastline") { t.kind = PlaceKind::coast; return t; }
    if (closed && (natural == "water" || waterway == "riverbank" || waterway == "dock" || one_of(land, {"basin", "reservoir"}) || leisure == "swimming_pool")) { t.kind = PlaceKind::water, t.area = true; return t; }
    if (one_of(waterway, {"river", "stream", "canal", "ditch", "drain"})) {
        t.kind = PlaceKind::stream;
        t.width = std::clamp(metres(tag("width")), 0.0, 400.0);
        if (t.width <= 0) t.width = waterway == "river" ? 14 : waterway == "canal" ? 10 : waterway == "stream" ? 2.5 : 1.5;
        return t;
    }
    if (natural == "tree_row") { t.kind = PlaceKind::tree_row; return t; }
    if (!barrier.empty()) {
        if (one_of(barrier, {"wall", "city_wall", "retaining_wall"})) t.kind = PlaceKind::wall;
        else if (one_of(barrier, {"fence", "guard_rail", "handrail"})) t.kind = PlaceKind::fence;
        else if (barrier == "hedge") t.kind = PlaceKind::hedge;
        else return std::nullopt;
        t.height = std::clamp(metres(tag("height")), 0.0, 30.0);
        return t;
    }
    if (!closed) return std::nullopt;
    t.area = true;
    if (man == "bridge") t.kind = PlaceKind::bridge;
    else if (one_of(natural, {"wood", "scrub"}) || land == "forest") t.kind = PlaceKind::wood;
    else if (one_of(land, {"farmland", "vineyard", "orchard", "allotments", "plant_nursery"})) t.kind = PlaceKind::field;
    else if (one_of(land, {"grass", "meadow", "village_green", "recreation_ground", "cemetery"}) || one_of(leisure, {"park", "garden", "pitch", "golf_course"}) || one_of(natural, {"grassland", "heath"})) t.kind = PlaceKind::grass;
    else if (one_of(natural, {"sand", "beach", "bare_rock", "scree", "shingle"}) || land == "quarry") t.kind = PlaceKind::sand;
    else if (one_of(amenity, {"parking", "marketplace"}) || man == "pier" || tag("place") == "square") t.kind = PlaceKind::paved;
    else return std::nullopt;
    return t;
}

bool good(GeoPoint p) { return std::isfinite(p.lon) && std::isfinite(p.lat) && std::abs(p.lon) <= 540 && std::abs(p.lat) <= 90; }
bool same(GeoPoint a, GeoPoint b) { return std::abs(a.lon - b.lon) < 1e-9 && std::abs(a.lat - b.lat) < 1e-9; }

// The outline of a large thing often comes in pieces that belong together.
std::vector<std::vector<GeoPoint>> join_rings(std::vector<std::vector<GeoPoint>> parts) {
    std::vector<std::vector<GeoPoint>> out;
    while (!parts.empty()) {
        std::vector<GeoPoint> ring = std::move(parts.back());
        parts.pop_back();
        while (ring.size() > 1 && !same(ring.front(), ring.back())) {
            const auto next = std::find_if(parts.begin(), parts.end(), [&](const auto& p) { return p.size() > 1 && (same(p.front(), ring.back()) || same(p.back(), ring.back())); });
            if (next == parts.end()) break;
            if (!same(next->front(), ring.back())) std::reverse(next->begin(), next->end());
            ring.insert(ring.end(), next->begin() + 1, next->end());
            parts.erase(next);
        }
        if (ring.size() >= 4 && same(ring.front(), ring.back())) ring.pop_back(), out.push_back(std::move(ring));
    }
    return out;
}
bool inside(const std::vector<GeoPoint>& ring, GeoPoint p) {
    bool in = false;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        if ((ring[i].lat > p.lat) != (ring[j].lat > p.lat) && p.lon < (ring[j].lon - ring[i].lon) * (p.lat - ring[i].lat) / (ring[j].lat - ring[i].lat) + ring[i].lon) in = !in;
    }
    return in;
}

struct Limits {
    std::size_t points = 0;
    bool full = false;
    bool add(std::vector<PlaceThing>& out, PlaceThing t) {
        for (const auto& line : t.lines) points += line.size();
        if (out.size() >= max_place_things || points > max_place_points) full = true;
        else out.push_back(std::move(t));
        return !full;
    }
};
Error too_much() { return Error{ErrorCode::too_large, "there are too many things in this area.", "", "Choose a smaller area."}; }

std::string text_of(const Json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number() || v.is_boolean()) return v.dump();
    return {};
}
const Json* member(const Json& o, const char* name) {
    if (!o.is_object()) return nullptr;
    const auto it = o.find(name);
    return it == o.end() ? nullptr : &*it;
}

} // namespace

bool knows_epsg(int epsg) { return epsg == 4326 || epsg == 4258 || epsg == 4269 || epsg == 3857 || epsg == 900913 || utm(epsg).zone; }
GeoPoint to_degrees(GeoXY p, int epsg) {
    if (const Zone z = utm(epsg); z.zone) return from_utm(p, z);
    if (epsg == 3857 || epsg == 900913) return {p.x / earth / rad, (2 * std::atan(std::exp(p.y / earth)) - std::numbers::pi / 2) / rad};
    return {p.x, p.y};
}
GeoXY from_degrees(GeoPoint p, int epsg) {
    if (const Zone z = utm(epsg); z.zone) return to_utm(p, z);
    if (epsg == 3857 || epsg == 900913) return {p.lon * rad * earth, std::asinh(std::tan(std::clamp(p.lat, -85.06, 85.06) * rad)) * earth};
    return {p.lon, p.lat};
}

LocalFrame::LocalFrame(GeoPoint middle) : middle_(middle) {
    const double e2 = flat * (2 - flat), s = std::sin(middle.lat * rad), w = 1 - e2 * s * s;
    east_ = std::max(1.0, earth / std::sqrt(w) * std::cos(middle.lat * rad) * rad);
    north_ = earth * (1 - e2) / (w * std::sqrt(w)) * rad;
}

Result<std::vector<PlaceThing>> read_overpass(std::string_view json) {
    const Json root = Json::parse(json, nullptr, false);
    const Json* elements = member(root, "elements");
    if (!elements || !elements->is_array()) return Error{ErrorCode::corrupt, "the answer of the map server is not understood.", "", "Try again in a minute. The free servers are sometimes busy."};
    std::vector<PlaceThing> out;
    Limits limits;
    const auto line_of = [](const Json* list) {
        std::vector<GeoPoint> line;
        if (list && list->is_array()) for (const Json& p : *list) {
            const Json *lat = member(p, "lat"), *lon = member(p, "lon");
            if (lat && lon && lat->is_number() && lon->is_number()) if (const GeoPoint g{lon->get<double>(), lat->get<double>()}; good(g)) line.push_back(g);
        }
        return line;
    };
    for (const Json& e : *elements) {
        const Json *type = member(e, "type"), *tags = member(e, "tags");
        if (!type || !type->is_string() || !tags) continue;
        const Tags tag = [&](const char* name) { const Json* v = member(*tags, name); return v ? text_of(*v) : std::string(); };
        const std::string kind = type->get<std::string>();
        if (kind == "node") {
            const Json *lat = member(e, "lat"), *lon = member(e, "lon");
            if (!lat || !lon || !lat->is_number() || !lon->is_number()) continue;
            if (auto t = thing_of(tag, false, true)) {
                t->lines = {{{lon->get<double>(), lat->get<double>()}}};
                if (good(t->lines[0][0]) && !limits.add(out, std::move(*t))) return too_much();
            }
        } else if (kind == "way") {
            std::vector<GeoPoint> line = line_of(member(e, "geometry"));
            if (line.size() < 2) continue;
            const bool closed = line.size() >= 4 && same(line.front(), line.back());
            if (auto t = thing_of(tag, closed, false)) {
                if (t->area) line.pop_back();
                t->lines.push_back(std::move(line));
                if (!limits.add(out, std::move(*t))) return too_much();
            }
        } else if (kind == "relation") {
            const Json* members = member(e, "members");
            auto t = thing_of(tag, true, false);
            if (!t || !t->area || !members || !members->is_array()) continue;
            std::vector<std::vector<GeoPoint>> outside, holes;
            for (const Json& m : *members) {
                const Json* role = member(m, "role");
                if (std::vector<GeoPoint> line = line_of(member(m, "geometry")); line.size() > 1) (role && role->is_string() && *role == "inner" ? holes : outside).push_back(std::move(line));
            }
            holes = join_rings(std::move(holes));
            for (auto& ring : join_rings(std::move(outside))) {
                PlaceThing one = *t;
                for (const auto& h : holes) if (inside(ring, h[0])) one.lines.push_back(h);
                one.lines.insert(one.lines.begin(), std::move(ring));
                if (!limits.add(out, std::move(one))) return too_much();
            }
        }
    }
    return out;
}

Result<std::vector<PlaceThing>> read_geojson(std::string_view json) {
    const auto wrong = [](std::string what) { return Error{ErrorCode::corrupt, std::move(what), "", "In QGIS, right-click the layer, choose Export > Save Features As, GeoJSON, and EPSG:4326."}; };
    // Hostile files are nested deeply. The library itself has no limit.
    int depth = 0;
    const Json root = Json::parse(json, [&](int d, Json::parse_event_t, Json&) { depth = std::max(depth, d); return d < 40; }, false);
    if (!root.is_object() || depth >= 40) return wrong("this is not a GeoJSON file.");
    int epsg = 4326;
    if (const Json* crs = member(root, "crs")) {
        const Json* p = member(*crs, "properties");
        const Json* name = p ? member(*p, "name") : nullptr;
        if (name && name->is_string()) {
            const std::string text = name->get<std::string>();
            if (const auto at = text.rfind("EPSG"); at != std::string::npos) {
                const auto digit = text.find_last_of(':');
                epsg = 0;
                if (digit != std::string::npos) std::from_chars(text.data() + digit + 1, text.data() + text.size(), epsg);
            }
        }
        if (!knows_epsg(epsg)) return Error{ErrorCode::unsupported, "the file uses the coordinate system EPSG:" + std::to_string(epsg) + ", which the editor does not know.", "", "Save it again in QGIS with EPSG:4326."};
    }
    const Json* features = member(root, "features");
    if (!features || !features->is_array()) return wrong("the file has no list of features.");
    struct Shape { int kind = 0; std::vector<std::vector<GeoPoint>> lines; const Json* tags = nullptr; }; // 0 point, 1 line, 2 area
    std::vector<Shape> shapes;
    std::size_t points = 0;
    bool bad = false;
    const auto line_of = [&](const Json& list) {
        std::vector<GeoPoint> line;
        if (list.is_array()) for (const Json& p : list) {
            if (!p.is_array() || p.size() < 2 || !p[0].is_number() || !p[1].is_number()) { bad = true; continue; }
            const GeoPoint g = to_degrees({p[0].get<double>(), p[1].get<double>()}, epsg);
            if (good(g)) line.push_back(g); else bad = true;
        }
        points += line.size();
        return line;
    };
    const auto area_of = [&](const Json& rings) {
        std::vector<std::vector<GeoPoint>> out;
        if (rings.is_array()) for (const Json& r : rings) {
            auto line = line_of(r);
            if (line.size() > 3 && same(line.front(), line.back())) line.pop_back();
            if (line.size() >= 3) out.push_back(std::move(line)); else if (out.empty()) break;
        }
        return out;
    };
    for (const Json& f : *features) {
        const Json *g = member(f, "geometry"), *tags = member(f, "properties");
        const Json *type = g ? member(*g, "type") : nullptr, *at = g ? member(*g, "coordinates") : nullptr;
        if (!type || !type->is_string() || !at || !at->is_array()) continue;
        const std::string kind = type->get<std::string>();
        const auto add = [&](int k, std::vector<std::vector<GeoPoint>> lines) { if (!lines.empty() && !lines[0].empty()) shapes.push_back({k, std::move(lines), tags}); };
        if (kind == "Point") add(0, {line_of(Json::array({*at}))});
        else if (kind == "MultiPoint") { for (const GeoPoint p : line_of(*at)) add(0, {{p}}); }
        else if (kind == "LineString") add(1, {line_of(*at)});
        else if (kind == "MultiLineString") { for (const Json& l : *at) add(1, {line_of(l)}); }
        else if (kind == "Polygon") add(2, area_of(*at));
        else if (kind == "MultiPolygon") { for (const Json& a : *at) add(2, area_of(a)); }
        if (shapes.size() > max_place_things * 2 || points > max_place_points) return too_much();
    }
    std::vector<PlaceThing> out;
    Limits limits;
    for (Shape& s : shapes) {
        const Json* more = s.tags ? member(*s.tags, "other_tags") : nullptr; // "height"=>"12","name"=>"Mill"
        const std::string others = more && more->is_string() ? more->get<std::string>() : std::string();
        const Tags tag = [&](const char* name) -> std::string {
            if (const Json* v = s.tags ? member(*s.tags, name) : nullptr; v && !v->is_null()) return text_of(*v);
            const std::string key = std::string("\"") + name + "\"=>\"";
            const auto from = others.find(key);
            if (from == std::string::npos) return {};
            const auto end = others.find('"', from + key.size());
            return end == std::string::npos ? std::string() : others.substr(from + key.size(), end - from - key.size());
        };
        const bool closed = s.kind == 2 || (s.kind == 1 && s.lines[0].size() >= 4 && same(s.lines[0].front(), s.lines[0].back()));
        auto t = thing_of(tag, closed, s.kind == 0);
        if (!t) continue;
        if (t->area && s.kind == 1) s.lines[0].pop_back();
        if (!t->area && s.kind == 2) s.lines[0].push_back(s.lines[0][0]);
        t->lines = s.lines;
        if (!limits.add(out, std::move(*t))) return too_much();
    }
    if (out.empty()) {
        for (Shape& s : shapes) {
            PlaceThing t;
            t.kind = s.kind == 0 ? PlaceKind::tree : s.kind == 1 ? PlaceKind::road : PlaceKind::building, t.area = s.kind == 2, t.house = true;
            t.width = s.kind == 1 ? 5.5 : 0;
            if (s.tags) for (const char* key : {"height", "HEIGHT", "Height", "hoehe", "hauteur"}) if (const Json* v = member(*s.tags, key); v && t.height <= 0) t.height = std::clamp(metres(text_of(*v)), 0.0, 900.0);
            t.lines = std::move(s.lines);
            if (!limits.add(out, std::move(t))) return too_much();
        }
    }
    if (out.empty()) return wrong(bad ? "the coordinates in the file are not on the Earth." : "the file has no shapes in it.");
    return out;
}

std::optional<GeoPoint> middle_of(const std::vector<PlaceThing>& things, double* radius) {
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (const PlaceThing& t : things) for (const auto& l : t.lines) for (const GeoPoint p : l) x0 = std::min(x0, p.lon), x1 = std::max(x1, p.lon), y0 = std::min(y0, p.lat), y1 = std::max(y1, p.lat);
    if (x1 < x0) return std::nullopt;
    const GeoPoint middle{(x0 + x1) / 2, (y0 + y1) / 2};
    if (radius) {
        const GeoXY m = LocalFrame(middle).to_metres({x1, y1});
        *radius = std::max(m.x, m.y);
    }
    return middle;
}

// ---- Heights
void fill_unknown(Raster& r) {
    const auto w = static_cast<std::size_t>(r.width), h = static_cast<std::size_t>(r.height);
    if (std::none_of(r.values.begin(), r.values.end(), [](float f) { return std::isfinite(f); })) { r.values.clear(), r.width = r.height = 0; return; }
    // The nearest known value in the row, then in the column.
    const auto run = [&](std::size_t from, std::size_t step, std::size_t count) {
        for (const bool backwards : {false, true}) {
            float last = NAN;
            for (std::size_t i = 0; i < count; ++i) {
                float& f = r.values[from + (backwards ? count - 1 - i : i) * step];
                if (std::isfinite(f)) last = f; else if (std::isfinite(last)) f = last;
            }
        }
    };
    if (std::all_of(r.values.begin(), r.values.end(), [](float f) { return std::isfinite(f); })) return;
    for (std::size_t y = 0; y < h; ++y) run(y * w, 1, w);
    for (std::size_t x = 0; x < w; ++x) run(x, w, h);
}

std::optional<double> HeightField::at(GeoPoint p) const {
    if (raster_.values.empty()) return std::nullopt;
    const GeoXY m = from_degrees(p, raster_.epsg);
    const double x = (m.x - raster_.left) / raster_.step_x - 0.5, y = (raster_.top - m.y) / raster_.step_y - 0.5;
    if (!(x >= -1 && y >= -1 && x <= raster_.width && y <= raster_.height)) return std::nullopt;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    const auto value = [&](int cx, int cy) {
        cx = std::clamp(cx, 0, raster_.width - 1), cy = std::clamp(cy, 0, raster_.height - 1);
        return static_cast<double>(raster_.values[static_cast<std::size_t>(cy) * static_cast<std::size_t>(raster_.width) + static_cast<std::size_t>(cx)]);
    };
    const auto curve = [](double a, double b, double c, double d, double t) { return b + 0.5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a))); };
    double rows[4];
    for (int i = 0; i < 4; ++i) rows[i] = curve(value(ix - 1, iy + i - 1), value(ix, iy + i - 1), value(ix + 1, iy + i - 1), value(ix + 2, iy + i - 1), x - ix);
    const double z = curve(rows[0], rows[1], rows[2], rows[3], y - iy);
    return std::isfinite(z) ? std::optional(z) : std::nullopt;
}

GeoXY to_world(GeoPoint p) {
    const double lat = std::clamp(p.lat, -web_map_edge, web_map_edge) * std::numbers::pi / 180;
    return {(p.lon + 180) / 360, (1 - std::asinh(std::tan(lat)) / std::numbers::pi) / 2};
}
GeoPoint from_world(GeoXY w) { return {w.x * 360 - 180, std::atan(std::sinh(std::numbers::pi * (1 - 2 * w.y))) * 180 / std::numbers::pi}; }
double metres_across(double lat) { return 2 * web_edge * std::cos(lat * std::numbers::pi / 180); }

TileSpan tiles_around(GeoPoint middle, double radius, int most, int finest) {
    const LocalFrame frame(middle);
    const GeoPoint a = frame.to_degrees({-radius, radius}), b = frame.to_degrees({radius, -radius});
    for (int zoom = finest;; --zoom) {
        const double size = 2 * web_edge / std::exp2(zoom);
        const auto tile = [&](GeoPoint p) {
            const GeoXY m = from_degrees(p, 3857);
            const int last = (1 << zoom) - 1;
            return std::array{std::clamp(static_cast<int>(std::floor((m.x + web_edge) / size)), 0, last), std::clamp(static_cast<int>(std::floor((web_edge - m.y) / size)), 0, last)};
        };
        const auto [x0, y0] = tile(a);
        const auto [x1, y1] = tile(b);
        const TileSpan span{zoom, std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1)};
        if (zoom == 0 || span.count() <= most) return span;
    }
}

Result<Raster> heights_from_tiles(const TileSpan& span, const std::vector<std::optional<Image>>& tiles) {
    const int across = span.x1 - span.x0 + 1, down = span.y1 - span.y0 + 1;
    if (across < 1 || down < 1 || across * down > 100 || tiles.size() != static_cast<std::size_t>(across * down)) return Error{ErrorCode::invalid_argument, "the pictures with heights do not fit together.", "", ""};
    Raster out;
    out.width = across * 256, out.height = down * 256, out.epsg = 3857;
    const double size = 2 * web_edge / std::exp2(span.zoom);
    out.left = -web_edge + span.x0 * size, out.top = web_edge - span.y0 * size, out.step_x = out.step_y = size / 256;
    out.values.assign(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height), NAN);
    for (int t = 0; t < across * down; ++t) {
        const auto& image = tiles[static_cast<std::size_t>(t)];
        if (!image) continue;
        if (image->width != 256 || image->height != 256 || image->rgba.size() < 256u * 256u * 4u) return Error{ErrorCode::corrupt, "a picture with heights has the wrong size.", "", "Try again."};
        for (int y = 0; y < 256; ++y) {
            for (int x = 0; x < 256; ++x) {
                const std::uint8_t* c = image->rgba.data() + (static_cast<std::size_t>(y) * 256 + static_cast<std::size_t>(x)) * 4;
                // The format is called terrarium, see docs/formats.md of tilezen/joerd.
                const double z = c[0] * 256.0 + c[1] + c[2] / 256.0 - 32768;
                if (std::abs(z) < 12000) out.values[static_cast<std::size_t>(t / across * 256 + y) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(t % across * 256 + x)] = static_cast<float>(z);
            }
        }
    }
    return out;
}

// ---- Searching
std::optional<GeoPoint> read_coordinates(std::string_view text) {
    // Links have the place in different spots, and a number for the zoom beside it.
    std::string_view rest = text;
    const bool link = text.find("://") != std::string_view::npos || text.find('/') != std::string_view::npos;
    if (link) {
        if (const auto at = text.find("mlat="); at != std::string_view::npos) rest = text.substr(at);
        else if (const auto at2 = text.find("/@"); at2 != std::string_view::npos) rest = text.substr(at2 + 2);
        else if (const auto at3 = text.find("map="); at3 != std::string_view::npos) {
            const auto slash = text.find('/', at3);
            if (slash == std::string_view::npos) return std::nullopt;
            rest = text.substr(slash + 1);
        } else if (const auto at4 = text.find("q="); at4 != std::string_view::npos) rest = text.substr(at4 + 2);
        else return std::nullopt;
    }
    std::vector<double> numbers;
    std::string sides;
    for (std::size_t i = 0; i < rest.size() && numbers.size() < 2;) {
        const char c = rest[i];
        if ((c >= '0' && c <= '9') || (c == '-' && i + 1 < rest.size() && rest[i + 1] >= '0' && rest[i + 1] <= '9')) {
            double v = 0;
            const auto [end, error] = std::from_chars(rest.data() + i, rest.data() + rest.size(), v);
            if (error != std::errc()) return std::nullopt;
            numbers.push_back(v);
            i = static_cast<std::size_t>(end - rest.data());
            continue;
        }
        // A name of a street with a number in it is no place on the Earth.
        if (!link && !(c == ',' || c == ' ' || c == ';' || c == '\t' || static_cast<unsigned char>(c) >= 128 || c == 'N' || c == 'S' || c == 'E' || c == 'W')) return std::nullopt;
        if (!link && (c == 'S' || c == 'W') && !numbers.empty()) numbers.back() = -numbers.back();
        ++i;
    }
    if (numbers.size() < 2) return std::nullopt;
    if (!link && rest.find('W') != std::string_view::npos && numbers[1] > 0) numbers[1] = -numbers[1];
    const GeoPoint p{numbers[1], numbers[0]};
    if (std::abs(p.lat) > 85 || std::abs(p.lon) > 180) return std::nullopt;
    return p;
}

Result<std::vector<PlaceFound>> read_place_names(std::string_view json) {
    const Json root = Json::parse(json, nullptr, false);
    if (!root.is_array()) return Error{ErrorCode::corrupt, "the answer of the search is not understood.", "", "Try again in a minute, or type the coordinates."};
    std::vector<PlaceFound> out;
    for (const Json& e : root) {
        const Json *name = member(e, "display_name"), *lat = member(e, "lat"), *lon = member(e, "lon");
        if (!name || !name->is_string() || !lat || !lon || out.size() >= 20) continue;
        const std::string a = text_of(*lat), b = text_of(*lon);
        GeoPoint p{1e9, 1e9};
        std::from_chars(a.data(), a.data() + a.size(), p.lat), std::from_chars(b.data(), b.data() + b.size(), p.lon);
        if (!good(p) || std::abs(p.lat) > 85) continue;
        PlaceFound found{name->get<std::string>().substr(0, 200), p};
        if (const Json* box = member(e, "boundingbox"); box && box->is_array() && box->size() == 4) { // south, north, west, east
            double side[4]{};
            bool fine = true;
            for (std::size_t i = 0; i < 4; ++i) {
                const std::string s = text_of((*box)[i]);
                fine &= std::from_chars(s.data(), s.data() + s.size(), side[i]).ec == std::errc{} && std::isfinite(side[i]);
            }
            if (fine) found.reach = std::clamp(std::max(side[1] - side[0], (side[3] - side[2]) * std::cos(p.lat * std::numbers::pi / 180)) * 111200 / 2, 0.0, 1e7);
        }
        out.push_back(std::move(found));
    }
    return out;
}

std::string overpass_question(GeoPoint middle, double radius) {
    const LocalFrame frame(middle);
    const GeoPoint a = frame.to_degrees({-radius, -radius}), b = frame.to_degrees({radius, radius});
    char box[160];
    std::snprintf(box, sizeof box, "[bbox:%.6f,%.6f,%.6f,%.6f]", a.lat, a.lon, b.lat, b.lon);
    return "[out:json][timeout:40][maxsize:67108864]" + std::string(box) +
           ";(wr[building];wr[\"building:part\"];way[highway];way[railway];way[waterway];wr[natural];node[natural=tree];wr[landuse];wr[leisure];way[barrier];wr[amenity~\"^(parking|marketplace)$\"];way[man_made=pier];wr[man_made=bridge];wr[place=square];);out tags geom qt;";
}

} // namespace spline
