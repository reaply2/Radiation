#pragma once
// Real places: where they are on the Earth, and what is there. Reads what
// OpenStreetMap answers and what QGIS saves as GeoJSON.
#include "core/result.h"
#include "vfs/image.h"
#include "vfs/raster.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spline {

struct GeoPoint { double lon = 0, lat = 0; }; // degrees, WGS 84
struct GeoXY { double x = 0, y = 0; };

// Coordinate systems by their EPSG number: 4326 (degrees), 3857 (web maps) and
// all UTM zones of WGS 84, ETRS89 and NAD83. The last two differ from the first
// by less than two metres.
bool knows_epsg(int epsg);
GeoPoint to_degrees(GeoXY p, int epsg);
GeoXY from_degrees(GeoPoint p, int epsg);

// The square picture of the whole Earth that web maps show: 0,0 is its north-west corner, 1,1 the south-east one.
constexpr double web_map_edge = 85.0511287798066; // degrees north and south, where it ends
GeoXY to_world(GeoPoint p);
GeoPoint from_world(GeoXY w);
double metres_across(double lat); // around the Earth at this place

// Metres to the east and north of a place. Right to about 10 cm within 2 km.
class LocalFrame {
public:
    explicit LocalFrame(GeoPoint middle);
    GeoXY to_metres(GeoPoint p) const { return {(p.lon - middle_.lon) * east_, (p.lat - middle_.lat) * north_}; }
    GeoPoint to_degrees(GeoXY m) const { return {middle_.lon + m.x / east_, middle_.lat + m.y / north_}; }
    GeoPoint middle() const { return middle_; }

private:
    GeoPoint middle_;
    double east_, north_; // metres per degree
};

// ---- What is there
enum class PlaceKind { building, building_part, road, rail, water, stream, coast, wood, grass, field, sand, paved, tree, tree_row, wall, fence, hedge, bridge }; // bridge: its outline. The ways on it are roads
struct PlaceThing {
    PlaceKind kind = PlaceKind::building;
    bool area = false;                        // the lines are closed: the first is the outside, the others are holes
    std::vector<std::vector<GeoPoint>> lines;
    double height = 0, min_height = 0;        // metres. 0 when it is not known
    double levels = 0, min_level = 0, roof_levels = 0, roof_height = 0;
    double width = 0;                         // of a road or a stream, metres
    std::string roof;                         // flat, gabled, hipped, pyramidal, ...
    std::string name;
    bool house = false, small = false, tall = false; // guesses for buildings without a height: a shed is small, a church is tall
    bool open_sides = false;                  // only a roof on posts
    bool bridge = false, tunnel = false, foot = false;
    int layer = 0;
};
constexpr std::size_t max_place_things = 60000, max_place_points = 2000000;
struct PlaceData {
    GeoPoint middle;
    double radius = 0;                        // metres to each side that were asked for
    std::string name;
    std::vector<PlaceThing> things;
    Raster heights;                           // no values when they are not known
    bool from_osm = false;                    // then the map must name OpenStreetMap, see its licence
};
Result<std::vector<PlaceThing>> read_overpass(std::string_view json);
// A layer without any known tag is taken for what its shapes look like: areas
// become buildings, lines roads and points trees.
Result<std::vector<PlaceThing>> read_geojson(std::string_view json);
std::optional<GeoPoint> middle_of(const std::vector<PlaceThing>& things, double* radius = nullptr);

// ---- Heights
void fill_unknown(Raster& heights); // from the values beside them
class HeightField {
public:
    explicit HeightField(const Raster& raster) : raster_(raster) {}
    std::optional<double> at(GeoPoint p) const; // metres, smooth between the values
private:
    const Raster& raster_;
};
// The pictures with heights that web maps use: 256 x 256 values each, in EPSG:3857.
struct TileSpan { int zoom = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0; int count() const { return (x1 - x0 + 1) * (y1 - y0 + 1); } };
TileSpan tiles_around(GeoPoint middle, double radius, int most = 25, int finest = 15);
// One picture per tile, in rows from the north. Nothing for one that is missing.
Result<Raster> heights_from_tiles(const TileSpan& span, const std::vector<std::optional<Image>>& tiles);

// ---- Searching
struct PlaceFound { std::string name; GeoPoint at; double reach = 0; }; // metres from its middle to its edge, 0 when not known
std::optional<GeoPoint> read_coordinates(std::string_view text); // "49.3, -1.24", or a link to a map on the web
Result<std::vector<PlaceFound>> read_place_names(std::string_view json);
std::string overpass_question(GeoPoint middle, double radius);

} // namespace spline
