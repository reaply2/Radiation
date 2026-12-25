#pragma once
// A whole landscape in one step: heights with weather on them, textures by
// slope and height, a way from one end to the other, water, plants, and
// mountains around it that close the map.
#include "map/landscape.h"

#include <array>
#include <functional>

namespace spline {

enum class LandKind { hills, valley, mountains, dunes, coast, islands };
const char* to_string(LandKind kind);

// Values from 0 to 1 in rows, the first row at the top (north).
struct HeightPicture {
    int width = 0, height = 0;
    std::vector<float> values;
    double at(double x, double y) const; // from 0 to 1 over the picture, y downwards
};

struct LandPlant {
    std::string model;     // its file
    double space = 200;    // usual distance to another one
    enum class Place { forest, meadow, rocky, shore } place = Place::forest;
};

struct LandSpec {
    LandKind kind = LandKind::hills;
    Vec3 middle;                 // z is the height of the way at its ends
    double width = 8192, depth = 8192, spacing = 128;
    double relief = 512;         // from the lowest to the highest place, without the mountains around it
    double detail = 0.5;         // 0 is wide and soft, 1 is rugged
    double weather = 0.5;        // how much the rain has worn away
    unsigned seed = 1;
    HeightPicture picture;       // used instead of a kind when it has values
    bool closed = true;          // mountains at the edges, too steep to climb
    bool way = true;             // from the west end to the east end, with a level place for a base at both
    double way_width = 320;
    std::string ground, steep, low, high, path; // textures. Empty ones are left out, except for the first
    double steep_from = 36;      // degrees
    std::string water;           // a texture for it. Empty for dry land
    std::string sky;             // empty for none
    std::vector<LandPlant> plants;
    double growth = 0.5;         // 0 for none, 1 for a jungle
};

struct LandResult {
    std::vector<ObjectId> objects;       // the ground first
    std::array<Vec3, 2> bases{};         // on the ground, west and east
    std::size_t plants = 0;
    bool wet = false;
    double water_level = 0;
};
// The heights alone, in rows from south to north. The same numbers on every system.
std::vector<double> land_heights(const LandSpec& spec, int columns, int rows);
Result<LandResult> make_landscape(MapDocument& document, MapEdit& edit, const LandSpec& spec);
constexpr std::size_t max_land_plants = 700; // each becomes solid shapes, and MAX_MAP_BRUSHES is 16384

// Level ground below these objects, with soft edges. The ground touches their lowest side.
Status fit_ground(MapDocument& document, MapEdit& edit, std::span<const ObjectId> objects, double soft);

// The heights of all ground as a picture, white is the highest place.
Result<HeightPicture> ground_picture(const MapContent& map, int longest_side, double& lowest, double& highest);

} // namespace spline
