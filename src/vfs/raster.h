#pragma once
// Heights of a real place, as programs for maps such as QGIS save them:
// GeoTIFF, and the text files that ESRI calls ASCII grids.
#include "core/result.h"

#include <string_view>
#include <vector>

namespace spline {

struct Raster {
    int width = 0, height = 0;
    std::vector<float> values;     // rows from north to south. NaN where nothing is known
    double left = 0, top = 0;      // the outer corner of the first value
    double step_x = 1, step_y = 1; // both positive
    int epsg = 0;                  // of the coordinates. 0 when the file does not say
};
constexpr std::size_t max_raster_values = 64u << 20;

Result<Raster> read_geotiff(std::string_view data);
Result<Raster> read_ascii_grid(std::string_view data); // without a coordinate system in it
Result<Raster> read_raster(std::string_view data);     // looks which one it is

} // namespace spline
